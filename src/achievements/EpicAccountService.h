#pragma once

#include "achievements/EpicAchievementApi.h"
#include "app/SecretService.h"

#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QSqlDatabase>

#include <functional>

class AppSettings;
class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

// Where the Epic sign-in is kept: Secret Service, or memory in tests. Each call runs on a
// worker thread.
struct EpicTokenStore {
  std::function<SecretResult(bool includeSecret)> lookup;
  std::function<SecretResult(QByteArray secret)> store;
  std::function<SecretResult()> clear;

  [[nodiscard]] static EpicTokenStore keyring();
};

// Read-only Epic Games achievements for games from Epic's own launcher. The player signs in
// once with an authorization code from Epic's website, as with Legendary and Heroic; the
// refresh token goes to Secret Service and the access token stays in memory. Omakade never
// reads the Epic launcher's own sign-in, and never unlocks or changes anything at Epic.
//
// The endpoints are Epic's unofficial ones (see EpicAchievementApi), so a change at Epic can
// stop a refresh; the cached list then stays as it was.
class EpicAccountService final : public QObject {
  Q_OBJECT
  // username and hasApiKey match the Steam, RetroAchievements and Xbox services, which the
  // game page binds the same way: the Epic display name, and whether an account is signed in.
  Q_PROPERTY(QString username READ username NOTIFY accountChanged)
  Q_PROPERTY(bool hasApiKey READ hasApiKey NOTIFY accountChanged)
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
  Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
  Q_PROPERTY(QString state READ state NOTIFY statusChanged)
  Q_PROPERTY(QUrl loginUrl READ loginUrl CONSTANT)

public:
  // A null network makes the service use its own.
  EpicAccountService(const QString& databasePath, AppSettings* settings,
                     QNetworkAccessManager* network = nullptr,
                     EpicTokenStore store = EpicTokenStore::keyring(), QObject* parent = nullptr);
  ~EpicAccountService() override;

  [[nodiscard]] QString username() const;
  [[nodiscard]] bool hasApiKey() const;
  [[nodiscard]] bool busy() const { return m_busy; }
  [[nodiscard]] QString statusText() const { return m_statusText; }
  [[nodiscard]] QString state() const { return m_state; }
  [[nodiscard]] QUrl loginUrl() const { return EpicAchievementApi::loginUrl(); }

  // Cached rows are kept under this key so an Epic app name cannot meet a Steam app ID.
  [[nodiscard]] static QString cacheKey(const QString& appName);

  // Exchanges the code Epic's page shows after sign-in for tokens. The whole page can be
  // pasted: the code is picked out of it.
  Q_INVOKABLE void signIn(QString pastedCode);
  // The same, with the page the player copied from Epic's website.
  Q_INVOKABLE void signInFromClipboard();
  // Ends the session at Epic when it can, and deletes the stored sign-in and every cached
  // Epic achievement.
  Q_INVOKABLE void signOut();
  Q_INVOKABLE void refreshAchievements(const QString& appName);
  Q_INVOKABLE void refreshAchievementsIfStale(const QString& appName);

signals:
  void accountChanged();
  void busyChanged();
  void statusChanged();
  void achievementsUpdated(const QString& key);
  void achievementsCleared();

private:
  enum class SecretAction { StoreSignIn, LookupForRefresh, StoreRefreshed, ClearSignOut, ClearExpired };
  enum class RequestKind { SignIn, Refresh, Definitions, Player };

  [[nodiscard]] QString sandboxId(const QString& appName) const;
  [[nodiscard]] bool accessTokenValid() const;
  void beginSecretOperation(SecretAction action, QByteArray secret = {});
  void finishSecretOperation();
  void send(const QNetworkRequest& request, const QByteArray& body, RequestKind kind);
  void handleReply(QNetworkReply* reply, RequestKind kind);
  void finishSignIn(EpicApiState state, const QByteArray& body);
  void startTokenRefresh();
  void finishTokenRefresh(EpicApiState state, const QByteArray& body);
  void expireSignIn();
  void startFetch();
  void finishFetch();
  bool persist(const EpicAchievementsResult& result);
  bool clearCachedAchievements();
  bool forgetAccount();
  void endRefresh();
  bool reportBusy();
  void setBusy(bool busy);
  void setStatus(const QString& state, const QString& text);

  AppSettings* m_settings = nullptr;
  QSqlDatabase m_database;
  // Why the refresh token Epic last issued is not in Secret Service, for the status. Empty once
  // one is saved or the account is gone.
  QString m_refreshNotSaved;
  QString m_connectionName;
  QNetworkAccessManager* m_network = nullptr;
  EpicTokenStore m_store;
  QFutureWatcher<SecretResult> m_secretWatcher;
  SecretAction m_secretAction = SecretAction::LookupForRefresh;
  EpicSession m_session;
  EpicSession m_pendingSession;
  QString m_appName;
  QString m_sandboxId;
  bool m_retried = false;
  QHash<QNetworkReply*, QByteArray> m_buffers;
  QByteArray m_definitions;
  QByteArray m_player;
  int m_pendingReplies = 0;
  EpicApiState m_fetchState = EpicApiState::Ready;
  QString m_pendingAutoRefresh;
  QString m_shownAppName;
  bool m_busy = false;
  QString m_statusText;
  QString m_state = QStringLiteral("local");
};
