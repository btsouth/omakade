#include "achievements/AchievementModel.h"
#include "achievements/EpicAccountService.h"
#include "achievements/EpicAchievementApi.h"
#include "app/AppSettings.h"
#include "library/GameRoles.h"
#include "library/LauncherGameModel.h"
#include "tracking/EpicGames.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QDateTime>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>
#include <QtTest>

#include <cstring>

// Every reply comes from the fixtures in tests/fixtures/epic-achievements; nothing here
// reaches Epic.
namespace {
constexpr auto kApp = "c0ffee00c0ffee00c0ffee00c0ffee01";
constexpr auto kSandbox = "bb00000000000000000000000000bb01";
constexpr auto kItem = "dd00000000000000000000000000dd01";
constexpr auto kAccount = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";
// What Epic's page shows after sign-in, with a made-up code.
constexpr auto kPastedPage =
    R"({"warning":"Do not share this code with any 3rd party service.","redirectUrl":)"
    R"("https://localhost/launcher/authorized?code=0123456789ABCDEF0123456789abcdef",)"
    R"("authorizationCode":"0123456789ABCDEF0123456789abcdef","exchangeCode":null,"sid":null})";

QByteArray fixture(const QString& name) {
  QFile file(QStringLiteral(OMAKADE_FIXTURE_DIR "/epic-achievements/") + name);
  if (!file.open(QIODevice::ReadOnly)) qFatal("missing fixture %s", qPrintable(name));
  return file.readAll();
}

class Reply final : public QNetworkReply {
public:
  Reply(const QNetworkRequest& request, QByteArray body, int status, bool offline, QObject* parent)
      : QNetworkReply(parent), m_body(std::move(body)) {
    setRequest(request);
    setUrl(request.url());
    if (offline) setError(HostNotFoundError, QStringLiteral("Host not found"));
    else setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
    open(QIODevice::ReadOnly);
    QTimer::singleShot(0, this, [this] {
      if (isFinished()) return;
      if (!m_body.isEmpty()) emit readyRead();
      setFinished(true);
      emit finished();
    });
  }
  void abort() override {
    if (isFinished()) return;
    setError(OperationCanceledError, QStringLiteral("Canceled"));
    setFinished(true);
    emit finished();
  }
  qint64 bytesAvailable() const override {
    return m_body.size() - m_offset + QNetworkReply::bytesAvailable();
  }

protected:
  qint64 readData(char* data, qint64 max) override {
    const qint64 count = qMin(max, static_cast<qint64>(m_body.size()) - m_offset);
    if (count <= 0) return -1;
    std::memcpy(data, m_body.constData() + m_offset, count);
    m_offset += count;
    return count;
  }

private:
  QByteArray m_body;
  qint64 m_offset = 0;
};

// Answers each Epic endpoint from a fixture and keeps what was asked.
class EpicNetwork final : public QNetworkAccessManager {
public:
  struct Answer {
    QByteArray body;
    int status = 200;
  };
  struct Sent {
    QNetworkRequest request;
    QByteArray body;
    Operation operation;
  };
  Answer token{fixture("token.json")};
  Answer refresh{fixture("token-refreshed.json")};
  Answer definitions{fixture("definitions.json")};
  Answer player{fixture("player.json")};
  bool offline = false;
  QList<Sent> sent;

  [[nodiscard]] QList<Sent> sentTo(const QString& kind) const {
    QList<Sent> matching;
    for (const Sent& item : sent)
      if (kindOf(item) == kind) matching.append(item);
    return matching;
  }

  [[nodiscard]] static QString kindOf(const Sent& item) {
    if (item.request.url().path().contains(QStringLiteral("/sessions/kill/")))
      return QStringLiteral("kill");
    if (item.request.url().path() == QStringLiteral("/account/api/oauth/token"))
      return item.body.contains("grant_type=refresh_token") ? QStringLiteral("refresh")
                                                            : QStringLiteral("token");
    if (item.body.contains("PlayerAchievement")) return QStringLiteral("player");
    return QStringLiteral("definitions");
  }

protected:
  QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request,
                               QIODevice* data) override {
    const Sent item{request, data != nullptr ? data->readAll() : QByteArray{}, operation};
    sent.append(item);
    const QString kind = kindOf(item);
    const Answer answer = kind == QStringLiteral("token")     ? token
                          : kind == QStringLiteral("refresh") ? refresh
                          : kind == QStringLiteral("player")  ? player
                          : kind == QStringLiteral("kill")    ? Answer{{}, 204}
                                                              : definitions;
    return new Reply(request, answer.body, answer.status, offline, this);
  }
};

// Secret Service, in memory.
struct MemoryStore {
  QMutex lock;
  QByteArray secret;
  bool available = true;
  // A keyring that reads but refuses one kind of write.
  bool storesFail = false;
  bool clearsFail = false;
  int stores = 0;
  int lookups = 0;

  EpicTokenStore store() {
    return {.lookup =
                [this](bool includeSecret) {
                  QMutexLocker locked(&lock);
                  ++lookups;
                  return SecretResult{.success = available,
                                      .found = available && !secret.isEmpty(),
                                      .secret = includeSecret ? secret : QByteArray{},
                                      .error = available ? QString{} : QStringLiteral("locked")};
                },
            .store =
                [this](QByteArray value) {
                  QMutexLocker locked(&lock);
                  ++stores;
                  const bool stored = available && !storesFail;
                  if (stored) secret = value;
                  return SecretResult{.success = stored, .found = stored,
                                      .secret = {}, .error = {}};
                },
            .clear = [this] {
              QMutexLocker locked(&lock);
              const bool cleared = available && !clearsFail;
              if (cleared) secret.clear();
              return SecretResult{.success = cleared, .found = false, .secret = {}, .error = {}};
            }};
  }
};

// A library database with the Epic launcher's cached game and the achievement tables.
QString makeDatabase(const QTemporaryDir& directory) {
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString name = QUuid::createUuid().toString();
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(path);
    if (!db.open()) qFatal("could not open the test database");
    QSqlQuery query(db);
    query.exec(QStringLiteral(
        "CREATE TABLE achievement_summary (app_id TEXT PRIMARY KEY, unlocked INTEGER NOT NULL, "
        "total INTEGER NOT NULL, source TEXT NOT NULL, updated_at INTEGER NOT NULL)"));
    query.exec(QStringLiteral(
        "CREATE TABLE achievements (app_id TEXT NOT NULL, api_name TEXT NOT NULL, title TEXT NOT "
        "NULL, description TEXT, icon_url TEXT, icon_path TEXT, unlocked INTEGER NOT NULL, "
        "unlock_time INTEGER NOT NULL, rarity REAL NOT NULL, hidden INTEGER NOT NULL, "
        "current_progress REAL NOT NULL, maximum_progress REAL NOT NULL, source TEXT NOT NULL, "
        "PRIMARY KEY(app_id, api_name))"));
    db.close();
  }
  QSqlDatabase::removeDatabase(name);
  LauncherGameModel games({.source = EpicGames::kSource, .key = QStringLiteral("epic"),
                           .description = {}, .scan = {}},
                          path);
  games.applyScan(
      {.games = {LauncherGameRecord{
           .gameId = QString::fromLatin1(kApp),
           .title = QStringLiteral("Fixture Quest"),
           .path = directory.filePath(QStringLiteral("FixtureQuest")),
           .serial = QStringLiteral("%1:%2:%3").arg(kSandbox, kItem, kApp)}},
       .roots = {directory.path()}});
  return path;
}

QVariantList rows(const QString& path, const QString& sql) {
  const QString name = QUuid::createUuid().toString();
  QVariantList result;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(path);
    db.open();
    QSqlQuery query(db);
    query.exec(sql);
    while (query.next()) {
      QVariantList row;
      for (int column = 0; column < query.record().count(); ++column)
        row.append(query.value(column));
      result.append(QVariant(row));
    }
    db.close();
  }
  QSqlDatabase::removeDatabase(name);
  return result;
}

QString key() { return EpicAccountService::cacheKey(QString::fromLatin1(kApp)); }
} // namespace

class EpicAchievementsTests final : public QObject {
  Q_OBJECT

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

  void readsThePastedCode() {
    const QString code = QStringLiteral("0123456789abcdef0123456789abcdef");
    QCOMPARE(EpicAchievementApi::authorizationCode(QString::fromLatin1(kPastedPage)), code);
    QCOMPARE(EpicAchievementApi::authorizationCode(QStringLiteral("  0123456789ABCDEF0123456789abcdef\n")),
             code);
    QCOMPARE(EpicAchievementApi::authorizationCode(
                 QStringLiteral("https://localhost/launcher/authorized?code=") + code),
             code);
    for (const char* refused :
         {"", "not a code", "0123456789abcdef0123456789abcde", "0123456789abcdef0123456789abcdef0",
          R"({"authorizationCode":null})", "0123456789abcdefg123456789abcdef"})
      QVERIFY2(EpicAchievementApi::authorizationCode(QString::fromLatin1(refused)).isEmpty(),
               refused);
  }

  void signInPageAndRequests() {
    const QUrl login = EpicAchievementApi::loginUrl();
    QCOMPARE(login.scheme(), QStringLiteral("https"));
    QCOMPARE(login.host(), QStringLiteral("www.epicgames.com"));
    const QUrl redirect(QUrlQuery(login).queryItemValue(QStringLiteral("redirectUrl"),
                                                       QUrl::FullyDecoded));
    QCOMPARE(redirect.host(), QStringLiteral("www.epicgames.com"));
    QCOMPARE(QUrlQuery(redirect).queryItemValue(QStringLiteral("responseType")),
             QStringLiteral("code"));
    QVERIFY(!QUrlQuery(redirect).queryItemValue(QStringLiteral("clientId")).isEmpty());

    QCOMPARE(EpicAchievementApi::refreshBody("eg1~a+b/c="),
             QByteArray("grant_type=refresh_token&refresh_token=eg1~a%2Bb%2Fc%3D&token_type=eg1"));
    const QJsonObject player =
        QJsonDocument::fromJson(EpicAchievementApi::playerRequest(kAccount, kSandbox)).object();
    QCOMPARE(player.value("variables").toObject().value("epicAccountId").toString(),
             QString::fromLatin1(kAccount));
    QCOMPARE(player.value("variables").toObject().value("sandboxId").toString(),
             QString::fromLatin1(kSandbox));
    QCOMPARE(EpicAchievementApi::locale(QLocale(QLocale::German, QLocale::Germany)),
             QStringLiteral("de-DE"));
    QCOMPARE(EpicAchievementApi::locale(QLocale::c()), QStringLiteral("en-US"));
  }

  void parsesTokens() {
    EpicSession session;
    QString error;
    QCOMPARE(EpicAchievementApi::parseSession(fixture("token.json"), 1000, &session, &error),
             EpicApiState::Ready);
    QCOMPARE(session.accessToken, QByteArray("eg1~fixture-access-token-0001"));
    QCOMPARE(session.accessExpiresAt, 1000 + 7200);
    QCOMPARE(session.refreshToken, QByteArray("eg1~fixture-refresh-token-0001"));
    QCOMPARE(session.refreshExpiresAt, 1000 + 1987200);
    QCOMPARE(session.accountId, QString::fromLatin1(kAccount));
    QCOMPARE(session.displayName, QStringLiteral("FixturePlayer"));

    // Only the refresh token and account are stored, never the access token.
    const QByteArray secret = EpicAchievementApi::storedSecret(session);
    QVERIFY(!secret.contains("access-token"));
    const EpicSession stored = EpicAchievementApi::sessionFromSecret(secret);
    QCOMPARE(stored.refreshToken, session.refreshToken);
    QCOMPARE(stored.refreshExpiresAt, session.refreshExpiresAt);
    QCOMPARE(stored.accountId, session.accountId);
    QVERIFY(stored.accessToken.isEmpty());
    QVERIFY(EpicAchievementApi::sessionFromSecret("not json").accountId.isEmpty());

    QCOMPARE(EpicAchievementApi::parseSession(fixture("token-invalid-grant.json"), 1000, &session,
                                              &error),
             EpicApiState::SignedOut);
    QVERIFY(!error.contains("fixture-refresh-token"));
    QCOMPARE(EpicAchievementApi::parseSession(
                 R"({"errorCode":"errors.com.epicgames.oauth.corrective_action_required"})", 1000,
                 &session),
             EpicApiState::SignedOut);
    QCOMPARE(EpicAchievementApi::parseSession(
                 R"({"errorCode":"errors.com.epicgames.common.throttled"})", 1000, &session),
             EpicApiState::RateLimited);
    QCOMPARE(EpicAchievementApi::parseSession("<html>", 1000, &session), EpicApiState::RemoteError);
    QJsonObject noAccount = QJsonDocument::fromJson(fixture("token.json")).object();
    noAccount.insert("account_id", "../../etc");
    QCOMPARE(EpicAchievementApi::parseSession(QJsonDocument(noAccount).toJson(), 1000, &session),
             EpicApiState::RemoteError);
  }

  void mapsAchievements() {
    EpicAchievementsResult result;
    QCOMPARE(EpicAchievementApi::parseAchievements(fixture("definitions.json"),
                                                   fixture("player.json"), &result),
             EpicApiState::Ready);
    QCOMPARE(result.achievements.size(), 4);
    QCOMPARE(result.unlocked, 1);

    const EpicAchievementRecord& unlocked = result.achievements.at(0);
    QCOMPARE(unlocked.apiName, QStringLiteral("FirstSteps"));
    QCOMPARE(unlocked.title, QStringLiteral("First Steps"));
    QVERIFY(unlocked.unlocked);
    QCOMPARE(unlocked.unlockTime,
             QDateTime::fromString("2026-11-02T19:45:10.123Z", Qt::ISODateWithMs).toSecsSinceEpoch());
    QCOMPARE(unlocked.rarity, 72.5);
    QVERIFY(unlocked.iconUrl.endsWith("/icons/unlocked01"));

    const EpicAchievementRecord& partway = result.achievements.at(1);
    QVERIFY(!partway.unlocked);
    QCOMPARE(partway.unlockTime, 0);
    QCOMPARE(partway.progress, 36.0);
    QVERIFY(partway.iconUrl.endsWith("/icons/locked02"));

    // A hidden achievement keeps its locked face until it is unlocked.
    const EpicAchievementRecord& hidden = result.achievements.at(2);
    QVERIFY(hidden.hidden);
    QCOMPARE(hidden.title, QStringLiteral("Hidden achievement"));
    QCOMPARE(hidden.progress, 0.0);

    // Images are taken only from Epic's achievement image host, over HTTPS.
    QVERIFY(result.achievements.at(3).iconUrl.isEmpty());
    QVERIFY(AchievementModel::acceptsIconUrl(QUrl(unlocked.iconUrl)));

    // A player with no record has everything locked.
    QCOMPARE(EpicAchievementApi::parseAchievements(fixture("definitions.json"),
                                                   fixture("player-none.json"), &result),
             EpicApiState::Ready);
    QCOMPARE(result.achievements.size(), 4);
    QCOMPARE(result.unlocked, 0);
  }

  void gamesWithoutAchievementsAndBadReplies() {
    EpicAchievementsResult result;
    for (const char* none : {"definitions-none.json", "definitions-null.json"}) {
      result.achievements.append(EpicAchievementRecord{});
      QCOMPARE(EpicAchievementApi::parseAchievements(fixture(none), fixture("player-none.json"),
                                                     &result),
               EpicApiState::Ready);
      QVERIFY(result.achievements.isEmpty());
    }
    QCOMPARE(EpicAchievementApi::parseAchievements(fixture("definitions.json"),
                                                   fixture("player-unauthorized.json"), &result),
             EpicApiState::SignedOut);
    QCOMPARE(EpicAchievementApi::parseAchievements(
                 R"({"errors":[{"message":"boom"}],"data":null})", fixture("player.json"), &result),
             EpicApiState::RemoteError);
    QCOMPARE(EpicAchievementApi::parseAchievements("<html>", fixture("player.json"), &result),
             EpicApiState::RemoteError);
    // A player without a record for the game is an explicit null.
    QCOMPARE(EpicAchievementApi::parseAchievements(
                 fixture("definitions.json"),
                 R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":null}}})",
                 &result),
             EpicApiState::Ready);
    QCOMPARE(result.unlocked, 0);
    // Anything missing or wrongly typed would read as "nothing unlocked" or "no achievements"
    // and overwrite the cache, so it is refused.
    for (const char* player :
         {"{}", R"({"data":{}})", R"({"data":{"PlayerAchievement":{}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":{}}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":["x"]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":"x"}]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":[]},{"playerAchievements":"x"}]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":[{"playerAchievement":"x"}]}]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":[{"playerAchievement":{"unlocked":true}}]}]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":[{"playerAchievement":{"achievementName":"FirstSteps"}}]}]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":[{"playerAchievement":{"achievementName":"FirstSteps","unlocked":"true"}}]}]}}}})",
          R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[{"playerAchievements":[{"playerAchievement":{"achievementName":"Collector","unlocked":false,"progress":"half"}}]}]}}}})"}) {
      QVERIFY2(EpicAchievementApi::parseAchievements(fixture("definitions.json"), player,
                                                     &result) == EpicApiState::RemoteError,
               player);
    }
    for (const char* definitions :
         {"{}", R"({"data":{"Achievement":{}}})",
          R"({"data":{"Achievement":{"productAchievementsRecordBySandbox":"x"}}})",
          R"({"data":{"Achievement":{"productAchievementsRecordBySandbox":{}}}})",
          R"({"data":{"Achievement":{"productAchievementsRecordBySandbox":{"totalAchievements":2,"achievements":[]}}}})",
          R"({"data":{"Achievement":{"productAchievementsRecordBySandbox":{"achievements":"x"}}}})"}) {
      QVERIFY2(EpicAchievementApi::parseAchievements(definitions, fixture("player.json"),
                                                     &result) == EpicApiState::RemoteError,
               definitions);
    }
    // An unlock in any record counts, whatever a later record says.
    QCOMPARE(EpicAchievementApi::parseAchievements(
                 fixture("definitions.json"),
                 R"({"data":{"PlayerAchievement":{"playerAchievementGameRecordsBySandbox":{"records":[)"
                 R"({"playerAchievements":[{"playerAchievement":{"achievementName":"FirstSteps","unlocked":true}}]},)"
                 R"({"playerAchievements":[{"playerAchievement":{"achievementName":"FirstSteps","unlocked":false}}]}]}}}})",
                 &result),
             EpicApiState::Ready);
    QCOMPARE(result.unlocked, 1);
    // A reply cut short after a 200 is not read, whatever arrived of it.
    QCOMPARE(EpicAchievementApi::classifyHttpResponse(200, true), EpicApiState::Offline);
    QCOMPARE(EpicAchievementApi::classifyHttpResponse(200, false), EpicApiState::Ready);
    QCOMPARE(EpicAchievementApi::classifyHttpResponse(400, true), EpicApiState::RemoteError);
    QJsonObject twice = QJsonDocument::fromJson(fixture("definitions.json")).object();
    QByteArray duplicated = QJsonDocument(twice).toJson();
    duplicated.replace("\"Collector\"", "\"FirstSteps\"");
    QCOMPARE(EpicAchievementApi::parseAchievements(duplicated, fixture("player.json"), &result),
             EpicApiState::RemoteError);
    QCOMPARE(EpicAchievementApi::parseAchievements(
                 QByteArray(EpicAchievementApi::kMaximumResponseBytes + 1, ' '),
                 fixture("player.json"), &result),
             EpicApiState::RemoteError);
  }

  void accountKeepsOnlyIdentityInSettings() {
    QTemporaryDir directory;
    const QString path = directory.filePath("config.toml");
    {
      AppSettings settings(path);
      settings.setEpicAccount(kAccount, QStringLiteral("  Fixture\nPlayer  "));
      settings.setEpicAccount(QStringLiteral("not-an-id"), QStringLiteral("Someone"));
    }
    AppSettings reloaded(path);
    // An invalid ID signs no one in.
    QVERIFY(reloaded.epicAccountId().isEmpty());
    reloaded.setEpicAccount(kAccount, QStringLiteral("  Fixture\nPlayer  "));
    AppSettings again(path);
    QCOMPARE(again.epicAccountId(), QString::fromLatin1(kAccount));
    QCOMPARE(again.epicDisplayName(), QStringLiteral("Fixture Player"));
    QVERIFY(!again.backupSettings().contains("epic_account_id"));
    QVERIFY(!again.backupSettings().contains("epic_display_name"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(!file.readAll().contains("token"));
    again.setEpicAccount({}, {});
    QVERIFY(AppSettings(path).epicAccountId().isEmpty());
  }

  void signInRefreshAndCache() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    {
      EpicAccountService service(database, &settings, &network, memory.store());
      QVERIFY(!service.hasApiKey());
      // Signed out, nothing is asked.
      service.refreshAchievementsIfStale(kApp);
      QVERIFY(network.sent.isEmpty());

      QSignalSpy account(&service, &EpicAccountService::accountChanged);
      QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
      service.signIn(QString::fromLatin1(kPastedPage));
      // The game on screen before signing in loads as soon as the sign-in is stored.
      QVERIFY(updated.wait(5000));
      QCOMPARE(updated.first().first().toString(), key());
      QVERIFY(service.hasApiKey());
      QTRY_VERIFY(!service.busy());
      QCOMPARE(service.username(), QStringLiteral("FixturePlayer"));
      QCOMPARE(service.state(), QStringLiteral("connected"));
      QCOMPARE(settings.epicAccountId(), QString::fromLatin1(kAccount));
      const QList<EpicNetwork::Sent> tokens = network.sentTo("token");
      QCOMPARE(tokens.size(), 1);
      QVERIFY(tokens.first().request.rawHeader("Authorization").startsWith("basic "));
      QCOMPARE(QUrlQuery(QString::fromLatin1(tokens.first().body)).queryItemValue("code"),
               QStringLiteral("0123456789abcdef0123456789abcdef"));
      QCOMPARE(tokens.first().request.url().scheme(), QStringLiteral("https"));
      QVERIFY(memory.secret.contains("fixture-refresh-token-0001"));
      QVERIFY(!memory.secret.contains("access-token"));

      QCOMPARE(service.state(), QStringLiteral("connected"));
      // The access token from the sign-in was used; there was no refresh.
      QVERIFY(network.sentTo("refresh").isEmpty());
      const EpicNetwork::Sent player = network.sentTo("player").first();
      QCOMPARE(player.request.rawHeader("Authorization"),
               QByteArray("bearer eg1~fixture-access-token-0001"));
      QCOMPARE(player.request.url().host(), QStringLiteral("launcher.store.epicgames.com"));
      // The definitions are public and go without the account's token.
      QVERIFY(network.sentTo("definitions").first().request.rawHeader("Authorization").isEmpty());

      const QVariantList summary = rows(
          database, "SELECT unlocked, total, source FROM achievement_summary WHERE app_id = '" +
                        key() + "'");
      QCOMPARE(summary.size(), 1);
      QCOMPARE(summary.first().toList(), (QVariantList{1, 4, QStringLiteral("epic")}));
      const QVariantList partway = rows(
          database, "SELECT current_progress, maximum_progress, rarity FROM achievements WHERE "
                    "api_name = 'Collector'");
      QCOMPARE(partway.first().toList(), (QVariantList{36.0, 100.0, 8.0}));

      // Fresh data is not asked for again.
      const qsizetype before = network.sent.size();
      service.refreshAchievementsIfStale(kApp);
      QVERIFY(!service.busy());
      QCOMPARE(network.sent.size(), before);
    }

    // After a restart the stored refresh token gets a new access token, and Epic's new
    // refresh token replaces it.
    {
      network.sent.clear();
      EpicAccountService service(database, &settings, &network, memory.store());
      QVERIFY(service.hasApiKey());
      QCOMPARE(memory.lookups, 0);
      QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
      service.refreshAchievements(kApp);
      QVERIFY(updated.wait(5000));
      QCOMPARE(memory.lookups, 1);
      const QList<EpicNetwork::Sent> refreshes = network.sentTo("refresh");
      QCOMPARE(refreshes.size(), 1);
      QVERIFY(refreshes.first().body.contains("fixture-refresh-token-0001"));
      QVERIFY(memory.secret.contains("fixture-refresh-token-0002"));
      QCOMPARE(network.sentTo("player").first().request.rawHeader("Authorization"),
               QByteArray("bearer eg1~fixture-access-token-0002"));

      // Offline keeps the cache.
      network.offline = true;
      service.refreshAchievements(kApp);
      QTRY_VERIFY(!service.busy());
      QCOMPARE(service.state(), QStringLiteral("offline"));
      QCOMPARE(rows(database, "SELECT count(*) FROM achievements WHERE source = 'epic'")
                   .first().toList().first().toInt(),
               4);
      QVERIFY(service.hasApiKey());
    }
  }

  void refusedTokensAreRetriedOnceThenSignOut() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    EpicAccountService service(database, &settings, &network, memory.store());
    service.signIn(QStringLiteral("0123456789abcdef0123456789abcdef"));
    QTRY_VERIFY(service.hasApiKey());

    // A refused access token gets one refresh and one more try.
    network.player = {fixture("player-unauthorized.json"), 200};
    service.refreshAchievements(kApp);
    QTRY_VERIFY(!service.busy());
    QCOMPARE(network.sentTo("refresh").size(), 1);
    QCOMPARE(network.sentTo("player").size(), 2);
    QCOMPARE(service.state(), QStringLiteral("invalid-key"));
    QVERIFY(service.hasApiKey());

    // A refresh token Epic no longer accepts signs the account out and drops its cache.
    network.player = {fixture("player.json"), 200};
    service.refreshAchievements(kApp);
    QTRY_VERIFY(!service.busy());
    QVERIFY(rows(database, "SELECT count(*) FROM achievements WHERE source = 'epic'")
                .first().toList().first().toInt() > 0);
    network.player = {fixture("player-unauthorized.json"), 401};
    network.refresh = {fixture("token-invalid-grant.json"), 400};
    QSignalSpy cleared(&service, &EpicAccountService::achievementsCleared);
    service.refreshAchievements(kApp);
    QTRY_VERIFY(!service.busy());
    QVERIFY(!service.hasApiKey());
    QCOMPARE(service.state(), QStringLiteral("invalid-key"));
    QVERIFY(memory.secret.isEmpty());
    QVERIFY(settings.epicAccountId().isEmpty());
    QCOMPARE(cleared.size(), 1);
    QCOMPARE(rows(database, "SELECT count(*) FROM achievements WHERE source = 'epic'")
                 .first().toList().first().toInt(),
             0);
  }

  void gameOpenedDuringSignInLoadsAfterIt() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    EpicAccountService service(database, &settings, &network, memory.store());
    QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
    service.signIn(QString::fromLatin1(kPastedPage));
    QVERIFY(service.busy());
    service.refreshAchievementsIfStale(kApp);
    QVERIFY(updated.wait(5000));
    QCOMPARE(updated.first().first().toString(), key());
    QTRY_VERIFY(!service.busy());
    QCOMPARE(network.sentTo("player").size(), 1);
  }

  void switchingGamesDuringRefreshDropsTheOldMessage() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    EpicAccountService service(database, &settings, &network, memory.store());
    service.signIn(QString::fromLatin1(kPastedPage));
    QTRY_VERIFY(service.hasApiKey());
    QTRY_VERIFY(!service.busy());
    // A second game whose cached count is fresh, so opening it starts no refresh of its own.
    const QString other = QStringLiteral("c0ffee00c0ffee00c0ffee00c0ffee02");
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("other"));
      db.setDatabaseName(database);
      QVERIFY(db.open());
      QSqlQuery query(db);
      QVERIFY(query.exec(QStringLiteral("INSERT INTO achievement_summary VALUES('%1', 1, 2, 'epic', %2)")
                             .arg(EpicAccountService::cacheKey(other))
                             .arg(QDateTime::currentSecsSinceEpoch())));
      db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("other"));
    QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
    service.refreshAchievementsIfStale(kApp);
    QVERIFY(service.busy());
    service.refreshAchievementsIfStale(other);
    QVERIFY(updated.wait(5000));
    QCOMPARE(updated.first().first().toString(), key());
    QTRY_VERIFY(!service.busy());
    QCOMPARE(service.state(), QStringLiteral("connected"));
    QVERIFY(!service.statusText().contains(QStringLiteral("Updated")));
  }

  void expiredRefreshTokenAsksToSignInAgain() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    {
      EpicAccountService service(database, &settings, &network, memory.store());
      service.signIn(QString::fromLatin1(kPastedPage));
      QTRY_VERIFY(service.hasApiKey());
      QTRY_VERIFY(!service.busy());
    }
    // The stored refresh token ran out while Omakade was closed.
    QJsonObject stored = QJsonDocument::fromJson(memory.secret).object();
    stored.insert(QStringLiteral("refresh_expires_at"), 1);
    memory.secret = QJsonDocument(stored).toJson(QJsonDocument::Compact);
    network.sent.clear();

    EpicAccountService service(database, &settings, &network, memory.store());
    QSignalSpy cleared(&service, &EpicAccountService::achievementsCleared);
    service.refreshAchievements(kApp);
    QTRY_VERIFY(!service.busy());
    QCOMPARE(service.state(), QStringLiteral("invalid-key"));
    QVERIFY(service.statusText().contains(QStringLiteral("Sign in again")));
    QVERIFY(!service.hasApiKey());
    QVERIFY(memory.secret.isEmpty());
    QCOMPARE(cleared.size(), 1);
    // Known to be expired, so Epic was not asked.
    QVERIFY(network.sentTo("refresh").isEmpty());
  }

  void keyringWritesThatFailAreReported() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    {
      EpicAccountService service(database, &settings, &network, memory.store());
      service.signIn(QString::fromLatin1(kPastedPage));
      QTRY_VERIFY(service.hasApiKey());
      QTRY_VERIFY(!service.busy());
    }
    const QByteArray signedIn = memory.secret;

    {
      // Epic replaces the refresh token, but the keyring will not take the new one.
      memory.storesFail = true;
      EpicAccountService service(database, &settings, &network, memory.store());
      QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
      service.refreshAchievements(kApp);
      QTRY_VERIFY(!service.busy());
      QCOMPARE(updated.size(), 1);
      QCOMPARE(service.state(), QStringLiteral("secret-service"));
      QVERIFY(service.statusText().contains(QStringLiteral("not saved")));
      QCOMPARE(memory.secret, signedIn);
      // Still unsaved, so another refresh and another game keep saying so.
      service.refreshAchievements(kApp);
      QTRY_VERIFY(!service.busy());
      QCOMPARE(updated.size(), 2);
      QCOMPARE(service.state(), QStringLiteral("secret-service"));
      service.refreshAchievementsIfStale(QStringLiteral("SomeOtherApp"));
      QTRY_VERIFY(!service.busy());
      memory.storesFail = false;
      // A refused access token leads to a new refresh token, which is saved this time.
      network.player = {fixture("player-unauthorized.json"), 200};
      service.refreshAchievements(kApp);
      QTRY_VERIFY(!service.busy());
      network.player = {fixture("player.json"), 200};
      service.refreshAchievements(kApp);
      QTRY_VERIFY(!service.busy());
      QCOMPARE(service.state(), QStringLiteral("connected"));
      QVERIFY(memory.secret != signedIn);
      memory.secret = signedIn;
    }

    // Epic ended the sign-in, and the keyring will not delete it: the account stays so
    // signing out can try again.
    QJsonObject stored = QJsonDocument::fromJson(memory.secret).object();
    stored.insert(QStringLiteral("refresh_expires_at"), 1);
    memory.secret = QJsonDocument(stored).toJson(QJsonDocument::Compact);
    memory.clearsFail = true;
    EpicAccountService service(database, &settings, &network, memory.store());
    service.refreshAchievements(kApp);
    QTRY_VERIFY(!service.busy());
    QCOMPARE(service.state(), QStringLiteral("secret-service"));
    QVERIFY(service.hasApiKey());
    QVERIFY(!memory.secret.isEmpty());
  }

  void refusedCodeAndLockedKeyring() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    EpicAccountService service(database, &settings, &network, memory.store());

    service.signIn(QStringLiteral("nothing to see"));
    QCOMPARE(service.state(), QStringLiteral("invalid-key"));
    QVERIFY(network.sent.isEmpty());
    // With no clipboard, or nothing usable on it, the copied-page sign-in asks again.
    service.signInFromClipboard();
    QCOMPARE(service.state(), QStringLiteral("invalid-key"));
    QVERIFY(service.statusText().contains(QStringLiteral("Ctrl+A")));
    QVERIFY(network.sent.isEmpty());

    network.token = {fixture("token-invalid-grant.json"), 400};
    service.signIn(QStringLiteral("0123456789abcdef0123456789abcdef"));
    QTRY_VERIFY(!service.busy());
    QCOMPARE(service.state(), QStringLiteral("invalid-key"));
    QVERIFY(!service.hasApiKey());

    // Without Secret Service the sign-in is not kept, so it does not count as signed in.
    network.token = {fixture("token.json"), 200};
    memory.available = false;
    service.signIn(QStringLiteral("0123456789abcdef0123456789abcdef"));
    QTRY_VERIFY(!service.busy());
    QCOMPARE(service.state(), QStringLiteral("secret-service"));
    QVERIFY(!service.hasApiKey());
    QVERIFY(settings.epicAccountId().isEmpty());
  }

  void gameWithoutAchievementsIsRemembered() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    network.definitions = {fixture("definitions-null.json"), 200};
    network.player = {fixture("player-none.json"), 200};
    MemoryStore memory;
    EpicAccountService service(database, &settings, &network, memory.store());
    service.signIn(QStringLiteral("0123456789abcdef0123456789abcdef"));
    QTRY_VERIFY(service.hasApiKey());
    QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
    service.refreshAchievements(kApp);
    QVERIFY(updated.wait(5000));
    AchievementModel model(database, &settings);
    model.load(key());
    QCOMPARE(model.total(), 0);
    QCOMPARE(model.statusText(), QStringLiteral("This game has no Epic achievements."));

    // A game the launcher's cache does not know is not asked about.
    const qsizetype before = network.sent.size();
    service.refreshAchievements(QStringLiteral("SomeOtherApp"));
    QCOMPARE(service.state(), QStringLiteral("unsupported"));
    QCOMPARE(network.sent.size(), before);
  }

  void signOutDeletesTokensAndCache() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    AppSettings settings(directory.filePath("config.toml"));
    EpicNetwork network;
    MemoryStore memory;
    EpicAccountService service(database, &settings, &network, memory.store());
    service.signIn(QStringLiteral("0123456789abcdef0123456789abcdef"));
    QTRY_VERIFY(service.hasApiKey());
    QSignalSpy updated(&service, &EpicAccountService::achievementsUpdated);
    service.refreshAchievements(kApp);
    QVERIFY(updated.wait(5000));

    QSignalSpy cleared(&service, &EpicAccountService::achievementsCleared);
    service.signOut();
    // Opened while signing out: a later sign-in must not go back to it.
    service.refreshAchievementsIfStale(QStringLiteral("SomeOtherApp"));
    service.refreshAchievementsIfStale(kApp);
    QTRY_VERIFY(!service.hasApiKey());
    QCOMPARE(service.state(), QStringLiteral("local"));
    QVERIFY(memory.secret.isEmpty());
    QVERIFY(settings.epicAccountId().isEmpty());
    QVERIFY(settings.epicDisplayName().isEmpty());
    QCOMPARE(cleared.size(), 1);
    QCOMPARE(rows(database, "SELECT count(*) FROM achievement_summary WHERE source = 'epic'")
                 .first().toList().first().toInt(),
             0);
    // The session is ended at Epic too.
    const QList<EpicNetwork::Sent> kills = network.sentTo("kill");
    QCOMPARE(kills.size(), 1);
    QCOMPARE(kills.first().operation, QNetworkAccessManager::DeleteOperation);
  }

  void libraryCardShowsTheCount() {
    QTemporaryDir directory;
    const QString database = makeDatabase(directory);
    LauncherGameModel games({.source = EpicGames::kSource, .key = QStringLiteral("epic"),
                             .description = {}, .scan = {}},
                            database);
    QCOMPARE(games.rowCount(), 1);
    QCOMPARE(games.data(games.index(0), GameRoles::AchievementsTotal).toInt(), 0);
    {
      const QString name = QUuid::createUuid().toString();
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
      db.setDatabaseName(database);
      QVERIFY(db.open());
      QSqlQuery query(db);
      QVERIFY(query.exec("INSERT INTO achievement_summary VALUES('" + key() + "', 3, 12, 'epic', 1)"));
      // Another source's row under the same key is not Epic's.
      QVERIFY(query.exec("INSERT INTO achievement_summary VALUES('" + QString::fromLatin1(kApp) +
                         "', 9, 9, 'steam-web', 1)"));
      db.close();
      db = {};
      QSqlDatabase::removeDatabase(name);
    }
    games.setAchievementSummaries(QStringLiteral("epic"), [](const LauncherGameRecord& game) {
      return EpicAccountService::cacheKey(game.gameId);
    });
    QCOMPARE(games.data(games.index(0), GameRoles::AchievementsUnlocked).toInt(), 3);
    QCOMPARE(games.data(games.index(0), GameRoles::AchievementsTotal).toInt(), 12);
    QCOMPARE(games.data(games.index(0), GameRoles::Progress).toInt(), 25);
    {
      const QString name = QUuid::createUuid().toString();
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
      db.setDatabaseName(database);
      QVERIFY(db.open());
      QSqlQuery query(db);
      QVERIFY(query.exec("DELETE FROM achievement_summary WHERE source = 'epic'"));
      db.close();
      db = {};
      QSqlDatabase::removeDatabase(name);
    }
    QSignalSpy changed(&games, &QAbstractItemModel::dataChanged);
    games.reloadAchievementSummary(key());
    QCOMPARE(changed.size(), 1);
    QCOMPARE(games.data(games.index(0), GameRoles::AchievementsTotal).toInt(), 0);
  }
};

QTEST_GUILESS_MAIN(EpicAchievementsTests)
#include "EpicAchievementsTests.moc"
