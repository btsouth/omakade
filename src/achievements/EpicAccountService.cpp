#include "achievements/EpicAccountService.h"

#include "app/AppSettings.h"
#include "tracking/EpicGames.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSqlQuery>
#include <QTimer>
#include <QtConcurrent>

namespace {
constexpr auto kSecretSchema = "io.github.tsouth89.Omakade.Epic";
constexpr auto kSecretService = "epic-account";
constexpr qint64 kAchievementRefreshSeconds = 15 * 60;
// An access token this close to expiry is refreshed first rather than sent.
constexpr qint64 kAccessTokenMarginSeconds = 60;
constexpr int kTransferTimeoutMs = 20000;

QString messageForState(EpicApiState state, const QString& detail = {}) {
  switch (state) {
  case EpicApiState::Offline:
    return QStringLiteral("Epic is unreachable. Showing cached achievement data.");
  case EpicApiState::SignedOut:
    return detail.isEmpty() ? QStringLiteral("Epic did not accept the sign-in. Sign in again in "
                                             "Settings → Connections.")
                            : detail;
  case EpicApiState::RateLimited:
    return QStringLiteral("Epic is limiting requests. Try again later.");
  case EpicApiState::RemoteError:
    return detail.isEmpty() ? QStringLiteral("Epic could not refresh achievements.") : detail;
  case EpicApiState::Ready:
    return {};
  }
  return detail;
}

QString stateName(EpicApiState state) {
  switch (state) {
  case EpicApiState::Ready:
    return QStringLiteral("connected");
  case EpicApiState::Offline:
    return QStringLiteral("offline");
  case EpicApiState::SignedOut:
    return QStringLiteral("invalid-key");
  case EpicApiState::RateLimited:
    return QStringLiteral("rate-limited");
  case EpicApiState::RemoteError:
    return QStringLiteral("error");
  }
  return QStringLiteral("error");
}

// A token reply: the network's verdict when the reply never arrived, otherwise what the body
// says. Epic answers a refused code or refresh token with a 400 and a body saying why.
EpicApiState sessionReply(EpicApiState http, const QByteArray& body, EpicSession* session,
                          QString* error) {
  if (http == EpicApiState::Offline || http == EpicApiState::RateLimited) return http;
  const EpicApiState parsed =
      EpicAchievementApi::parseSession(body, QDateTime::currentSecsSinceEpoch(), session, error);
  // Tokens under an error status are not trusted.
  return http != EpicApiState::Ready && parsed == EpicApiState::Ready ? EpicApiState::RemoteError
                                                                      : parsed;
}

QString signedInText(const QString& name) {
  return name.isEmpty() ? QStringLiteral("Signed in to Epic")
                        : QStringLiteral("Signed in to Epic as %1").arg(name);
}
} // namespace

EpicTokenStore EpicTokenStore::keyring() {
  return {.lookup =
              [](bool includeSecret) {
                return Keyring::lookup(kSecretSchema, "service", kSecretService, includeSecret);
              },
          .store =
              [](QByteArray secret) {
                return Keyring::store(kSecretSchema, "Omakade Epic Games sign-in", "service",
                                      kSecretService, std::move(secret));
              },
          .clear = [] { return Keyring::clear(kSecretSchema, "service", kSecretService); }};
}

EpicAccountService::EpicAccountService(const QString& databasePath, AppSettings* settings,
                                       QNetworkAccessManager* network, EpicTokenStore store,
                                       QObject* parent)
    : QObject(parent), m_settings(settings),
      m_connectionName(
          QStringLiteral("omakade-epic-account-%1").arg(reinterpret_cast<quintptr>(this))),
      m_network(network != nullptr ? network : new QNetworkAccessManager(this)),
      m_store(std::move(store)) {
  m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
  m_database.setDatabaseName(databasePath);
  m_database.open();
  connect(&m_secretWatcher, &QFutureWatcher<SecretResult>::finished, this,
          &EpicAccountService::finishSecretOperation);
  // Nothing touches Secret Service until a refresh needs the stored sign-in, so a locked
  // keyring does not prompt at every start.
  if (hasApiKey()) setStatus(QStringLiteral("connected"), signedInText(username()));
  else setStatus(QStringLiteral("local"), QStringLiteral("Not signed in to Epic"));
}

EpicAccountService::~EpicAccountService() {
  for (QNetworkReply* reply : m_buffers.keys()) {
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
  }
  if (m_secretWatcher.isRunning()) m_secretWatcher.waitForFinished();
  m_session.accessToken.fill('\0');
  m_session.refreshToken.fill('\0');
  m_database.close();
  m_database = {};
  QSqlDatabase::removeDatabase(m_connectionName);
}

QString EpicAccountService::username() const {
  return m_settings == nullptr ? QString{} : m_settings->epicDisplayName();
}

bool EpicAccountService::hasApiKey() const {
  return m_settings != nullptr && !m_settings->epicAccountId().isEmpty();
}

QString EpicAccountService::cacheKey(const QString& appName) {
  return QStringLiteral("epic:") + appName;
}

// The game's namespace, which is its achievement sandbox, from the launcher source's cache:
// the record's serial is the launcher's `<namespace>:<item id>:<app name>`.
QString EpicAccountService::sandboxId(const QString& appName) const {
  if (!m_database.isOpen()) return {};
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("SELECT record FROM epic_games WHERE game_id = ?"));
  query.addBindValue(appName);
  if (!query.exec() || !query.next()) return {};
  const QStringList parts = QJsonDocument::fromJson(query.value(0).toByteArray())
                                .object()
                                .value(QStringLiteral("serial"))
                                .toString()
                                .split(QLatin1Char(':'));
  if (parts.size() != 3 || parts.at(2) != appName) return {};
  for (const QString& part : parts)
    if (!EpicGames::validId(part)) return {};
  return parts.first();
}

bool EpicAccountService::accessTokenValid() const {
  return !m_session.accessToken.isEmpty() &&
         m_session.accessExpiresAt - kAccessTokenMarginSeconds > QDateTime::currentSecsSinceEpoch();
}

bool EpicAccountService::reportBusy() {
  if (!m_busy && !m_secretWatcher.isRunning()) return false;
  setStatus(m_state, QStringLiteral("Epic is still busy. Try again in a moment."));
  return true;
}

void EpicAccountService::signIn(QString pastedCode) {
  if (reportBusy()) {
    pastedCode.fill(QChar::Null);
    return;
  }
  QString code = EpicAchievementApi::authorizationCode(pastedCode);
  pastedCode.fill(QChar::Null);
  if (code.isEmpty()) {
    setStatus(QStringLiteral("invalid-key"),
              QStringLiteral("That text has no Epic sign-in code. Copy the whole page Epic "
                             "shows after you sign in, then try again."));
    return;
  }
  setBusy(true);
  setStatus(QStringLiteral("refreshing"), QStringLiteral("Signing in to Epic"));
  QNetworkRequest request(EpicAchievementApi::tokenUrl());
  request.setHeader(QNetworkRequest::ContentTypeHeader,
                    QStringLiteral("application/x-www-form-urlencoded"));
  request.setRawHeader("Authorization", EpicAchievementApi::clientAuthorization());
  QByteArray body = EpicAchievementApi::authorizationCodeBody(code);
  code.fill(QChar::Null);
  send(request, body, RequestKind::SignIn);
  body.fill('\0');
}

void EpicAccountService::signInFromClipboard() {
  if (reportBusy()) return;
  // Without a GUI application, as in tests, there is no clipboard to read.
  QClipboard* clipboard = qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr
                              ? QGuiApplication::clipboard()
                              : nullptr;
  QString copied = clipboard != nullptr ? clipboard->text() : QString{};
  if (EpicAchievementApi::authorizationCode(copied).isEmpty()) {
    copied.fill(QChar::Null);
    setStatus(QStringLiteral("invalid-key"),
              QStringLiteral("The copied text has no Epic sign-in code. On Epic's page, select "
                             "everything with Ctrl+A, copy it with Ctrl+C, then try again."));
    return;
  }
  // The code is a one-time credential for the account, so it does not stay on the clipboard.
  if (clipboard->text() == copied) clipboard->clear();
  signIn(std::move(copied));
}

void EpicAccountService::finishSignIn(EpicApiState state, const QByteArray& body) {
  QString error;
  EpicSession session;
  state = sessionReply(state, body, &session, &error);
  if (state != EpicApiState::Ready) {
    // Still signed out, so a game opened meanwhile has nothing to load.
    m_pendingAutoRefresh.clear();
    setBusy(false);
    setStatus(state == EpicApiState::SignedOut ? QStringLiteral("invalid-key") : stateName(state),
              state == EpicApiState::Offline ? QStringLiteral("Epic is unreachable. Try again "
                                                              "when you are online.")
                                             : messageForState(state, error));
    return;
  }
  m_pendingSession = session;
  beginSecretOperation(SecretAction::StoreSignIn, EpicAchievementApi::storedSecret(session));
}

void EpicAccountService::signOut() {
  if (reportBusy()) return;
  // Ending the session at Epic is a courtesy: without it the deleted refresh token simply
  // expires. A failure is not reported.
  if (accessTokenValid()) {
    QNetworkRequest request(EpicAchievementApi::killSessionUrl(m_session.accessToken));
    request.setRawHeader("Authorization", "bearer " + m_session.accessToken);
    request.setTransferTimeout(kTransferTimeoutMs);
    QNetworkReply* reply = m_network->deleteResource(request);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
  }
  setBusy(true);
  beginSecretOperation(SecretAction::ClearSignOut);
}

void EpicAccountService::refreshAchievementsIfStale(const QString& appName) {
  if (!EpicGames::validId(appName)) return;
  // A message about the last game does not belong on this one.
  if (appName != m_shownAppName) {
    m_shownAppName = appName;
    if (m_state != QStringLiteral("refreshing") && hasApiKey() && m_refreshNotSaved.isEmpty())
      setStatus(QStringLiteral("connected"), signedInText(username()));
  }
  if (m_busy || m_secretWatcher.isRunning()) {
    m_pendingAutoRefresh = appName;
    return;
  }
  if (!hasApiKey() || !m_database.isOpen()) return;
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral(
      "SELECT updated_at FROM achievement_summary WHERE app_id = ? AND source = 'epic'"));
  query.addBindValue(cacheKey(appName));
  if (query.exec() && query.next() &&
      QDateTime::currentSecsSinceEpoch() - query.value(0).toLongLong() <
          kAchievementRefreshSeconds) {
    return;
  }
  refreshAchievements(appName);
}

void EpicAccountService::refreshAchievements(const QString& appName) {
  if (!EpicGames::validId(appName) || m_busy || m_secretWatcher.isRunning()) return;
  if (!hasApiKey()) {
    setStatus(QStringLiteral("setup"),
              QStringLiteral("Sign in to Epic in Settings → Connections to see Epic achievements."));
    return;
  }
  const QString sandbox = sandboxId(appName);
  if (sandbox.isEmpty()) {
    setStatus(QStringLiteral("unsupported"),
              QStringLiteral("This game does not say which Epic product it is."));
    return;
  }
  m_appName = appName;
  m_sandboxId = sandbox;
  m_retried = false;
  setBusy(true);
  setStatus(QStringLiteral("refreshing"), QStringLiteral("Reading Epic achievements"));
  if (accessTokenValid()) startFetch();
  else if (!m_session.refreshToken.isEmpty()) startTokenRefresh();
  else beginSecretOperation(SecretAction::LookupForRefresh);
}

void EpicAccountService::startTokenRefresh() {
  if (m_session.refreshExpiresAt > 0 &&
      m_session.refreshExpiresAt <= QDateTime::currentSecsSinceEpoch()) {
    // Known to be expired, so there is no reply to read. Not from inside the Secret Service
    // reply that may have led here.
    QTimer::singleShot(0, this, [this] { expireSignIn(); });
    return;
  }
  QNetworkRequest request(EpicAchievementApi::tokenUrl());
  request.setHeader(QNetworkRequest::ContentTypeHeader,
                    QStringLiteral("application/x-www-form-urlencoded"));
  request.setRawHeader("Authorization", EpicAchievementApi::clientAuthorization());
  QByteArray body = EpicAchievementApi::refreshBody(m_session.refreshToken);
  send(request, body, RequestKind::Refresh);
  body.fill('\0');
}

void EpicAccountService::finishTokenRefresh(EpicApiState state, const QByteArray& body) {
  QString error;
  EpicSession session;
  state = sessionReply(state, body, &session, &error);
  if (state == EpicApiState::Ready && session.accountId != m_settings->epicAccountId()) {
    state = EpicApiState::SignedOut;
  }
  if (state == EpicApiState::SignedOut) {
    expireSignIn();
    return;
  }
  if (state != EpicApiState::Ready) {
    setStatus(stateName(state), messageForState(state, error));
    endRefresh();
    return;
  }
  if (session.displayName.isEmpty()) session.displayName = m_settings->epicDisplayName();
  m_session = session;
  // Epic hands out a new refresh token with each refresh, so keep the new one.
  beginSecretOperation(SecretAction::StoreRefreshed, EpicAchievementApi::storedSecret(session));
}

// The stored sign-in has expired or was revoked, so it is of no further use.
void EpicAccountService::expireSignIn() {
  m_session = {};
  beginSecretOperation(SecretAction::ClearExpired);
}

void EpicAccountService::startFetch() {
  m_definitions.clear();
  m_player.clear();
  m_fetchState = EpicApiState::Ready;
  m_pendingReplies = 2;
  QNetworkRequest definitions(EpicAchievementApi::graphqlUrl());
  definitions.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  send(definitions,
       EpicAchievementApi::definitionsRequest(m_sandboxId,
                                              EpicAchievementApi::locale(QLocale::system())),
       RequestKind::Definitions);
  // Only the player's own progress needs the account; the definitions are public.
  QNetworkRequest player(EpicAchievementApi::graphqlUrl());
  player.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  player.setRawHeader("Authorization", "bearer " + m_session.accessToken);
  send(player, EpicAchievementApi::playerRequest(m_session.accountId, m_sandboxId),
       RequestKind::Player);
}

void EpicAccountService::finishFetch() {
  EpicApiState state = m_fetchState;
  QString error;
  EpicAchievementsResult result;
  if (state == EpicApiState::Ready) {
    state = EpicAchievementApi::parseAchievements(m_definitions, m_player, &result, &error);
  }
  m_definitions.clear();
  m_player.clear();
  if (state == EpicApiState::SignedOut && !m_retried) {
    // The access token was refused before it should have expired: get a new one, once.
    m_retried = true;
    m_session.accessToken.fill('\0');
    m_session.accessToken.clear();
    startTokenRefresh();
    return;
  }
  // Another game may be on screen by now; what this game's refresh says does not belong on
  // its page. Being offline or rate limited holds for every game, so that still shows.
  const bool offScreen = !m_shownAppName.isEmpty() && m_shownAppName != m_appName;
  const bool affectsEveryGame = state == EpicApiState::Offline ||
                                state == EpicApiState::RateLimited ||
                                state == EpicApiState::SignedOut;
  if (state != EpicApiState::Ready) {
    if (offScreen && !affectsEveryGame) setStatus(QStringLiteral("connected"), signedInText(username()));
    else setStatus(stateName(state), messageForState(state, error));
  } else if (!persist(result)) {
    if (offScreen) setStatus(QStringLiteral("connected"), signedInText(username()));
    else setStatus(QStringLiteral("error"), QStringLiteral("Could not cache Epic achievements"));
  } else {
    if (offScreen) {
      setStatus(QStringLiteral("connected"), signedInText(username()));
    } else {
      setStatus(QStringLiteral("connected"),
                result.achievements.isEmpty()
                    ? QStringLiteral("Epic lists no achievements for this game")
                    : QStringLiteral("Updated %1 Epic achievements").arg(result.achievements.size()));
    }
    emit achievementsUpdated(cacheKey(m_appName));
  }
  if (!m_refreshNotSaved.isEmpty()) {
    // Say so, or the next start may fail with a refresh token Epic has already replaced.
    setStatus(QStringLiteral("secret-service"),
              m_refreshNotSaved + QStringLiteral(". The renewed Epic sign-in was not saved, so you "
                                                 "may need to sign in again after restarting."));
  }
  endRefresh();
}

void EpicAccountService::endRefresh() {
  setBusy(false);
  if (!m_pendingAutoRefresh.isEmpty()) {
    const QString next = m_pendingAutoRefresh;
    m_pendingAutoRefresh.clear();
    QTimer::singleShot(0, this, [this, next] { refreshAchievementsIfStale(next); });
  }
}

void EpicAccountService::send(const QNetworkRequest& prepared, const QByteArray& body,
                              RequestKind kind) {
  QNetworkRequest request(prepared);
  request.setRawHeader("User-Agent", EpicAchievementApi::userAgent());
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::ManualRedirectPolicy);
  request.setTransferTimeout(kTransferTimeoutMs);
  QNetworkReply* reply = m_network->post(request, body);
  m_buffers.insert(reply, {});
  // The transfer timeout only catches a silent server; this also ends one that trickles.
  QTimer::singleShot(kTransferTimeoutMs, reply, [reply] {
    if (reply->isRunning()) reply->abort();
  });
  connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
    QByteArray& buffer = m_buffers[reply];
    buffer.append(reply->readAll());
    if (buffer.size() > EpicAchievementApi::kMaximumResponseBytes) reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply, kind] { handleReply(reply, kind); });
}

void EpicAccountService::handleReply(QNetworkReply* reply, RequestKind kind) {
  QByteArray body = m_buffers.take(reply);
  body.append(reply->readAll());
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  const bool networkError = reply->error() != QNetworkReply::NoError;
  EpicApiState state = EpicAchievementApi::classifyHttpResponse(status, networkError);
  if (body.size() > EpicAchievementApi::kMaximumResponseBytes) {
    state = EpicApiState::RemoteError;
    body.clear();
  }
  reply->deleteLater();

  switch (kind) {
  case RequestKind::SignIn:
    finishSignIn(state, body);
    break;
  case RequestKind::Refresh:
    finishTokenRefresh(state, body);
    break;
  case RequestKind::Definitions:
  case RequestKind::Player:
    if (state != EpicApiState::Ready && m_fetchState == EpicApiState::Ready) m_fetchState = state;
    // A refused token wins over another failure, so the retry can happen.
    if (state == EpicApiState::SignedOut) m_fetchState = state;
    (kind == RequestKind::Definitions ? m_definitions : m_player) = body;
    if (--m_pendingReplies == 0) finishFetch();
    break;
  }
  body.fill('\0');
}

void EpicAccountService::beginSecretOperation(SecretAction action, QByteArray secret) {
  if (m_secretWatcher.isRunning()) return;
  m_secretAction = action;
  setBusy(true);
  m_secretWatcher.setFuture(
      QtConcurrent::run([store = m_store, action, secret = std::move(secret)]() mutable {
        QMutexLocker keyring(&secretServiceLock());
        if (action == SecretAction::LookupForRefresh) return store.lookup(true);
        if (action == SecretAction::StoreSignIn || action == SecretAction::StoreRefreshed) {
          SecretResult result = store.store(secret);
          secret.fill('\0');
          return result;
        }
        return store.clear();
      }));
}

void EpicAccountService::finishSecretOperation() {
  SecretResult result = m_secretWatcher.future().takeResult();
  const auto unavailable = [&result] {
    return result.error.isEmpty() ? QStringLiteral("Secret Service is unavailable")
                                  : QStringLiteral("Secret Service: %1").arg(result.error);
  };
  switch (m_secretAction) {
  case SecretAction::StoreSignIn: {
    EpicSession session = m_pendingSession;
    m_pendingSession = {};
    if (!result.success) {
      // Without a stored sign-in Omakade would forget it on the next start. Nothing can be
      // read without one, so a game opened meanwhile waits for the next visit.
      m_pendingAutoRefresh.clear();
      setBusy(false);
      setStatus(QStringLiteral("secret-service"),
                unavailable() + QStringLiteral(". The Epic sign-in was not saved."));
      return;
    }
    m_refreshNotSaved.clear();
    // Cached rows belong to whoever was signed in before.
    if (m_settings->epicAccountId() != session.accountId) {
      clearCachedAchievements();
      emit achievementsCleared();
    }
    m_session = session;
    m_settings->setEpicAccount(session.accountId, session.displayName);
    emit accountChanged();
    setStatus(QStringLiteral("connected"), signedInText(session.displayName));
    // Load the game opened during sign-in, or else the one shown last, so its page fills in
    // without another visit.
    if (m_pendingAutoRefresh.isEmpty()) m_pendingAutoRefresh = m_shownAppName;
    endRefresh();
    return;
  }
  case SecretAction::LookupForRefresh: {
    if (!result.success) {
      setStatus(QStringLiteral("secret-service"), unavailable());
      endRefresh();
      return;
    }
    const EpicSession stored = EpicAchievementApi::sessionFromSecret(result.secret);
    result.secret.fill('\0');
    if (stored.accountId.isEmpty() || stored.accountId != m_settings->epicAccountId()) {
      // Signed in once, but the stored sign-in is gone, such as after a new keyring.
      forgetAccount();
      setStatus(QStringLiteral("setup"),
                QStringLiteral("Sign in to Epic again in Settings → Connections."));
      endRefresh();
      return;
    }
    m_session = stored;
    m_session.displayName = m_settings->epicDisplayName();
    startTokenRefresh();
    return;
  }
  case SecretAction::StoreRefreshed:
    // The new refresh token is in memory either way; a failed write only means the next
    // start signs in with the older one, which Epic may already have retired.
    if (!result.success) {
      qWarning() << "omakade: could not store the refreshed Epic sign-in";
      m_refreshNotSaved = unavailable();
    } else {
      m_refreshNotSaved.clear();
    }
    startFetch();
    return;
  case SecretAction::ClearSignOut:
    // A game opened meanwhile must not refresh under a later sign-in.
    m_pendingAutoRefresh.clear();
    setBusy(false);
    if (!result.success) {
      setStatus(QStringLiteral("secret-service"),
                unavailable() + QStringLiteral(". The Epic sign-in was not deleted."));
      return;
    }
    setStatus(QStringLiteral("local"),
              forgetAccount() ? QStringLiteral("Signed out of Epic")
                              : QStringLiteral("Signed out of Epic, but its cached achievements "
                                               "could not be deleted."));
    return;
  case SecretAction::ClearExpired:
    if (!result.success) {
      // The account stays, so signing out can try the deletion again.
      setStatus(QStringLiteral("secret-service"),
                unavailable() + QStringLiteral(". Epic ended the sign-in, but it was not deleted. "
                                               "Sign out of Epic in Settings → Connections."));
      endRefresh();
      return;
    }
    forgetAccount();
    setStatus(QStringLiteral("invalid-key"),
              QStringLiteral("Epic ended the sign-in. Sign in again in Settings → Connections."));
    endRefresh();
    return;
  }
}

// Forgets the account and everything cached for it. False when the cache could not be deleted.
bool EpicAccountService::forgetAccount() {
  m_session.accessToken.fill('\0');
  m_session.refreshToken.fill('\0');
  m_session = {};
  m_refreshNotSaved.clear();
  const bool cleared = clearCachedAchievements();
  m_settings->setEpicAccount({}, {});
  emit achievementsCleared();
  emit accountChanged();
  return cleared;
}

bool EpicAccountService::clearCachedAchievements() {
  if (!m_database.isOpen()) return false;
  QSqlQuery query(m_database);
  const bool achievements = query.exec(QStringLiteral("DELETE FROM achievements WHERE source = 'epic'"));
  const bool summaries =
      query.exec(QStringLiteral("DELETE FROM achievement_summary WHERE source = 'epic'"));
  if (!achievements || !summaries)
    qWarning() << "omakade: could not delete cached Epic achievements";
  return achievements && summaries;
}

bool EpicAccountService::persist(const EpicAchievementsResult& result) {
  if (!m_database.isOpen() || !m_database.transaction()) return false;
  const QString key = cacheKey(m_appName);
  QSqlQuery query(m_database);
  // An icon already downloaded for the same image is kept.
  QHash<QString, QPair<QString, QString>> icons;
  query.prepare(
      QStringLiteral("SELECT api_name, icon_url, icon_path FROM achievements WHERE app_id = ?"));
  query.addBindValue(key);
  bool okay = query.exec();
  while (okay && query.next())
    icons.insert(query.value(0).toString(), {query.value(1).toString(), query.value(2).toString()});
  query.prepare(QStringLiteral(
      "INSERT INTO achievement_summary(app_id, unlocked, total, source, updated_at) VALUES(?, ?, "
      "?, 'epic', ?) ON CONFLICT(app_id) DO UPDATE SET unlocked = excluded.unlocked, total = "
      "excluded.total, source = excluded.source, updated_at = excluded.updated_at"));
  query.addBindValue(key);
  query.addBindValue(result.unlocked);
  query.addBindValue(static_cast<int>(result.achievements.size()));
  query.addBindValue(QDateTime::currentSecsSinceEpoch());
  okay = okay && query.exec();
  query.prepare(QStringLiteral("DELETE FROM achievements WHERE app_id = ?"));
  query.addBindValue(key);
  okay = okay && query.exec();
  for (const EpicAchievementRecord& achievement : result.achievements) {
    const QPair<QString, QString> icon = icons.value(achievement.apiName);
    query.prepare(QStringLiteral(
        "INSERT INTO achievements(app_id, api_name, title, description, icon_url, icon_path, "
        "unlocked, unlock_time, rarity, hidden, current_progress, maximum_progress, source) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'epic')"));
    query.addBindValue(key);
    query.addBindValue(achievement.apiName);
    query.addBindValue(achievement.title);
    query.addBindValue(achievement.description);
    query.addBindValue(achievement.iconUrl);
    query.addBindValue(icon.first == achievement.iconUrl ? icon.second : QString{});
    query.addBindValue(achievement.unlocked);
    query.addBindValue(achievement.unlockTime);
    query.addBindValue(achievement.rarity);
    query.addBindValue(achievement.hidden);
    const bool partway = !achievement.unlocked && achievement.progress > 0;
    query.addBindValue(partway ? achievement.progress : 0.0);
    query.addBindValue(partway ? 100.0 : 0.0);
    okay = okay && query.exec();
  }
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    return false;
  }
  return true;
}

void EpicAccountService::setBusy(bool busy) {
  if (m_busy == busy) return;
  m_busy = busy;
  emit busyChanged();
}

void EpicAccountService::setStatus(const QString& state, const QString& text) {
  m_state = state;
  m_statusText = text;
  emit statusChanged();
}
