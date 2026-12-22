#include "achievements/EpicAchievementApi.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>

namespace {
// The public client the Epic launcher signs in with, which Legendary and Heroic use too.
// Its authorization codes come from Epic's own redirect page, so no local web server or
// custom URL scheme is needed.
constexpr auto kClientId = "34a02cf8f4414e29b15921876da36f9a";
constexpr auto kClientSecret = "daafbccc737745039dffe53d94fc76cf";
constexpr auto kAccountHost = "account-public-service-prod03.ol.epicgames.com";
constexpr auto kStoreHost = "launcher.store.epicgames.com";
constexpr auto kIconHost = "shared-static-prod.epicgames.com";

constexpr auto kDefinitionsQuery =
    "query Achievement($sandboxId: String!, $locale: String!) { Achievement { "
    "productAchievementsRecordBySandbox(sandboxId: $sandboxId, locale: $locale) { productId "
    "totalAchievements achievements { achievement { name hidden unlockedDisplayName "
    "lockedDisplayName unlockedDescription lockedDescription unlockedIconLink lockedIconLink "
    "rarity { percent } } } } } }";
constexpr auto kPlayerQuery =
    "query PlayerAchievement($epicAccountId: String!, $sandboxId: String!) { PlayerAchievement "
    "{ playerAchievementGameRecordsBySandbox(epicAccountId: $epicAccountId, sandboxId: "
    "$sandboxId) { records { playerAchievements { playerAchievement { achievementName unlocked "
    "progress unlockDate } } } } } }";

QJsonObject parseObject(const QByteArray& contents, bool* okay) {
  if (contents.size() > EpicAchievementApi::kMaximumResponseBytes) {
    *okay = false;
    return {};
  }
  QJsonParseError error;
  const QJsonDocument document = QJsonDocument::fromJson(contents, &error);
  *okay = error.error == QJsonParseError::NoError && document.isObject();
  return *okay ? document.object() : QJsonObject{};
}

// A token Epic issued: printable ASCII with no spaces, of a sane length.
bool validToken(const QString& token) {
  static const QRegularExpression pattern(
      QRegularExpression::anchoredPattern(QStringLiteral("[!-~]{16,8192}")));
  return pattern.match(token).hasMatch();
}

// When a token expires, from `<key>` in seconds or `<key>_at` as an ISO time.
qint64 expiry(const QJsonObject& object, const QString& seconds, const QString& at, qint64 now) {
  const QJsonValue relative = object.value(seconds);
  if (relative.isDouble() && relative.toDouble() > 0) {
    return now + static_cast<qint64>(relative.toDouble());
  }
  const QDateTime when = QDateTime::fromString(object.value(at).toString(), Qt::ISODateWithMs);
  return when.isValid() ? when.toSecsSinceEpoch() : 0;
}

// A GraphQL reply that reports errors. Epic's gateway puts an HTTP status in each error's
// extensions; a 401 or 403 there means the access token was refused.
EpicApiState graphqlErrors(const QJsonObject& root) {
  const QJsonArray errors = root.value(QStringLiteral("errors")).toArray();
  if (errors.isEmpty()) return EpicApiState::Ready;
  for (const QJsonValue& value : errors) {
    const QJsonObject extensions = value.toObject().value(QStringLiteral("extensions")).toObject();
    const int status = extensions.value(QStringLiteral("statusCode")).toInt();
    if (status == 401 || status == 403) return EpicApiState::SignedOut;
    if (status == 429) return EpicApiState::RateLimited;
  }
  return EpicApiState::RemoteError;
}

QString text(const QJsonObject& object, const char* preferred, const char* fallback,
             qsizetype limit) {
  QString value = object.value(QLatin1String(preferred)).toString().trimmed();
  if (value.isEmpty()) value = object.value(QLatin1String(fallback)).toString().trimmed();
  return value.left(limit);
}
} // namespace

namespace EpicAchievementApi {

QUrl loginUrl() {
  const QByteArray redirect = QByteArrayLiteral("https://www.epicgames.com/id/api/redirect?clientId=") +
                              kClientId + QByteArrayLiteral("&responseType=code");
  return QUrl::fromEncoded(QByteArrayLiteral("https://www.epicgames.com/id/login?redirectUrl=") +
                               QUrl::toPercentEncoding(QString::fromLatin1(redirect)),
                           QUrl::StrictMode);
}

QUrl tokenUrl() {
  return QUrl(QStringLiteral("https://%1/account/api/oauth/token").arg(QLatin1String(kAccountHost)));
}

QUrl killSessionUrl(const QByteArray& accessToken) {
  QUrl url;
  url.setScheme(QStringLiteral("https"));
  url.setHost(QString::fromLatin1(kAccountHost));
  url.setPath(QStringLiteral("/account/api/oauth/sessions/kill/") +
              QString::fromLatin1(accessToken));
  return url;
}

QUrl graphqlUrl() {
  return QUrl(QStringLiteral("https://%1/graphql").arg(QLatin1String(kStoreHost)));
}

QByteArray clientAuthorization() {
  return QByteArrayLiteral("basic ") +
         (QByteArray(kClientId) + ':' + QByteArray(kClientSecret)).toBase64();
}

// Epic's store answers its own launcher; a request without a launcher user agent can be
// turned away by its bot protection.
QByteArray userAgent() { return QByteArrayLiteral("EpicGamesLauncher/17.2.0 (Omakade)"); }

QString authorizationCode(const QString& pasted) {
  static const QRegularExpression bare(
      QRegularExpression::anchoredPattern(QStringLiteral("[0-9A-Fa-f]{32}")));
  static const QRegularExpression embedded(
      QStringLiteral("(?:\"authorizationCode\"\\s*:\\s*\"|[?&]code=)([0-9A-Fa-f]{32})(?![0-9A-Fa-f])"));
  const QString trimmed = pasted.trimmed();
  if (trimmed.size() > 4096) return {};
  if (bare.match(trimmed).hasMatch()) return trimmed.toLower();
  const QRegularExpressionMatch match = embedded.match(trimmed);
  return match.hasMatch() ? match.captured(1).toLower() : QString{};
}

bool validAccountId(const QString& accountId) {
  static const QRegularExpression pattern(
      QRegularExpression::anchoredPattern(QStringLiteral("[0-9a-f]{32}")));
  return pattern.match(accountId).hasMatch();
}

QString locale(const QLocale& locale) {
  static const QRegularExpression pattern(
      QRegularExpression::anchoredPattern(QStringLiteral("[a-z]{2,3}(-[A-Z]{2})?")));
  QString name = locale.name();
  name.replace(QLatin1Char('_'), QLatin1Char('-'));
  return pattern.match(name).hasMatch() ? name : QStringLiteral("en-US");
}

QByteArray authorizationCodeBody(const QString& code) {
  return QByteArrayLiteral("grant_type=authorization_code&code=") + QUrl::toPercentEncoding(code) +
         QByteArrayLiteral("&token_type=eg1");
}

QByteArray refreshBody(const QByteArray& refreshToken) {
  return QByteArrayLiteral("grant_type=refresh_token&refresh_token=") +
         QUrl::toPercentEncoding(QString::fromLatin1(refreshToken)) +
         QByteArrayLiteral("&token_type=eg1");
}

EpicApiState classifyHttpResponse(int statusCode, bool networkError) {
  if (statusCode == 401 || statusCode == 403) return EpicApiState::SignedOut;
  if (statusCode == 429) return EpicApiState::RateLimited;
  // A success status on a reply that was cut short, such as by the deadline, is not a success.
  if (statusCode >= 200 && statusCode < 300)
    return networkError ? EpicApiState::Offline : EpicApiState::Ready;
  if (statusCode > 0) return EpicApiState::RemoteError;
  return networkError ? EpicApiState::Offline : EpicApiState::RemoteError;
}

EpicApiState parseSession(const QByteArray& json, qint64 now, EpicSession* session,
                          QString* error) {
  const auto fail = [error](EpicApiState state, const QString& message) {
    if (error != nullptr) *error = message;
    return state;
  };
  bool okay = false;
  const QJsonObject root = parseObject(json, &okay);
  if (!okay) return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent an unreadable reply."));
  const QString errorCode = root.value(QStringLiteral("errorCode")).toString();
  if (!errorCode.isEmpty()) {
    if (errorCode.endsWith(QStringLiteral(".corrective_action_required"))) {
      return fail(EpicApiState::SignedOut,
                  QStringLiteral("Epic needs you to finish something on its website first. Sign "
                                 "in at epicgames.com, then try again."));
    }
    if (errorCode.contains(QStringLiteral("throttled"))) {
      return fail(EpicApiState::RateLimited,
                  QStringLiteral("Epic is limiting requests. Try again later."));
    }
    if (root.value(QStringLiteral("error")).toString() == QStringLiteral("invalid_grant") ||
        errorCode.contains(QStringLiteral("authorization_code")) ||
        errorCode.contains(QStringLiteral("refresh_token")) ||
        errorCode.contains(QStringLiteral("invalid_token"))) {
      return fail(EpicApiState::SignedOut,
                  QStringLiteral("Epic did not accept the sign-in. Sign in again for a new code."));
    }
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic could not sign you in."));
  }
  const QString access = root.value(QStringLiteral("access_token")).toString();
  const QString refresh = root.value(QStringLiteral("refresh_token")).toString();
  const QString accountId = root.value(QStringLiteral("account_id")).toString();
  if (!validToken(access) || !validToken(refresh) || !validAccountId(accountId)) {
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent an incomplete sign-in."));
  }
  EpicSession parsed{
      .accessToken = access.toLatin1(),
      .accessExpiresAt = expiry(root, QStringLiteral("expires_in"), QStringLiteral("expires_at"), now),
      .refreshToken = refresh.toLatin1(),
      .refreshExpiresAt = expiry(root, QStringLiteral("refresh_expires"),
                                 QStringLiteral("refresh_expires_at"), now),
      .accountId = accountId,
      .displayName = root.value(QStringLiteral("displayName")).toString().trimmed().left(64)};
  if (parsed.accessExpiresAt <= now) {
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent an expired sign-in."));
  }
  if (session != nullptr) *session = parsed;
  return EpicApiState::Ready;
}

QByteArray storedSecret(const EpicSession& session) {
  return QJsonDocument(QJsonObject{{QStringLiteral("account_id"), session.accountId},
                                   {QStringLiteral("refresh_token"),
                                    QString::fromLatin1(session.refreshToken)},
                                   {QStringLiteral("refresh_expires_at"),
                                    static_cast<double>(session.refreshExpiresAt)}})
      .toJson(QJsonDocument::Compact);
}

EpicSession sessionFromSecret(const QByteArray& secret) {
  bool okay = false;
  const QJsonObject root = parseObject(secret, &okay);
  const QString accountId = root.value(QStringLiteral("account_id")).toString();
  const QString refresh = root.value(QStringLiteral("refresh_token")).toString();
  if (!okay || !validAccountId(accountId) || !validToken(refresh)) return {};
  EpicSession session;
  session.refreshToken = refresh.toLatin1();
  session.refreshExpiresAt =
      static_cast<qint64>(root.value(QStringLiteral("refresh_expires_at")).toDouble());
  session.accountId = accountId;
  return session;
}

QByteArray definitionsRequest(const QString& sandboxId, const QString& locale) {
  return QJsonDocument(QJsonObject{{QStringLiteral("query"), QString::fromLatin1(kDefinitionsQuery)},
                                   {QStringLiteral("variables"),
                                    QJsonObject{{QStringLiteral("sandboxId"), sandboxId},
                                                {QStringLiteral("locale"), locale}}}})
      .toJson(QJsonDocument::Compact);
}

QByteArray playerRequest(const QString& accountId, const QString& sandboxId) {
  return QJsonDocument(QJsonObject{{QStringLiteral("query"), QString::fromLatin1(kPlayerQuery)},
                                   {QStringLiteral("variables"),
                                    QJsonObject{{QStringLiteral("epicAccountId"), accountId},
                                                {QStringLiteral("sandboxId"), sandboxId}}}})
      .toJson(QJsonDocument::Compact);
}

QString iconUrl(const QString& value) {
  const QUrl url(value);
  if (!url.isValid() || url.scheme() != QStringLiteral("https") || !url.userInfo().isEmpty() ||
      url.port() != -1 || url.host().toLower() != QLatin1String(kIconHost)) {
    return {};
  }
  return url.toString(QUrl::FullyEncoded);
}

namespace {
// The value under key when value is an object; undefined otherwise, so a missing or wrongly
// typed level shows as missing.
QJsonValue member(const QJsonValue& value, const char* key) {
  return value.isObject() ? value.toObject().value(QLatin1String(key)) : QJsonValue(QJsonValue::Undefined);
}

// Present, and either an explicit null or a list.
bool nullOrArray(const QJsonValue& value) { return value.isNull() || value.isArray(); }
} // namespace

EpicApiState parseAchievements(const QByteArray& definitions, const QByteArray& player,
                               EpicAchievementsResult* result, QString* error) {
  const auto fail = [error](EpicApiState state, const QString& message) {
    if (error != nullptr) *error = message;
    return state;
  };
  bool okay = false;
  const QJsonObject definitionsRoot = parseObject(definitions, &okay);
  if (!okay) return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent unreadable achievements."));
  if (const EpicApiState state = graphqlErrors(definitionsRoot); state != EpicApiState::Ready) {
    return fail(state, QStringLiteral("Epic could not list this game's achievements."));
  }
  const QJsonObject playerRoot = parseObject(player, &okay);
  if (!okay) return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent unreadable progress."));
  if (const EpicApiState state = graphqlErrors(playerRoot); state != EpicApiState::Ready) {
    return fail(state, QStringLiteral("Epic could not read your achievement progress."));
  }

  // Every level must be there with the right type. Epic answers a game without achievements
  // with an explicit null or an empty list; anything else is a reply Omakade does not
  // understand, and the cached list stays as it was.
  const QJsonValue product =
      member(member(definitionsRoot.value(QStringLiteral("data")), "Achievement"),
             "productAchievementsRecordBySandbox");
  const QJsonValue achievements = member(product, "achievements");
  if (!(product.isNull() || (product.isObject() && nullOrArray(achievements)))) {
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent unreadable achievements."));
  }
  const QJsonArray items = achievements.toArray();
  // Caching this would record a game that has achievements as one that has none.
  if (items.isEmpty() && member(product, "totalAchievements").toInt() > 0) {
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent an incomplete achievement list."));
  }
  if (items.size() > kMaximumAchievements) {
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic listed too many achievements."));
  }

  // The player's record: unlocked and in-progress achievements by name. A player who has
  // not played the game has no record.
  struct Progress {
    bool unlocked = false;
    double progress = 0.0;
    qint64 unlockTime = 0;
  };
  QHash<QString, Progress> progress;
  // A malformed reply would otherwise read as "nothing unlocked" and overwrite real progress.
  const auto unreadableProgress = [&fail] {
    return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent unreadable progress."));
  };
  const QJsonValue gameRecords =
      member(member(playerRoot.value(QStringLiteral("data")), "PlayerAchievement"),
             "playerAchievementGameRecordsBySandbox");
  const QJsonValue records = member(gameRecords, "records");
  if (!(gameRecords.isNull() || (gameRecords.isObject() && nullOrArray(records)))) {
    return unreadableProgress();
  }
  // Epic sends one record per game. Should it send more, an unlock in any of them counts.
  for (const QJsonValue& record : records.toArray()) {
    const QJsonValue entriesValue = member(record, "playerAchievements");
    if (!nullOrArray(entriesValue)) return unreadableProgress();
    for (const QJsonValue& value : entriesValue.toArray()) {
      const QJsonValue entryValue = member(value, "playerAchievement");
      if (!entryValue.isObject()) return unreadableProgress();
      const QJsonObject entry = entryValue.toObject();
      const QString name = entry.value(QStringLiteral("achievementName")).toString();
      const QJsonValue unlocked = entry.value(QStringLiteral("unlocked"));
      const QJsonValue amount = entry.value(QStringLiteral("progress"));
      // A wrongly typed field would read as locked and overwrite a cached unlock.
      if (name.isEmpty() || !unlocked.isBool() ||
          !(amount.isDouble() || amount.isNull() || amount.isUndefined())) {
        return unreadableProgress();
      }
      Progress state;
      state.unlocked = unlocked.toBool();
      state.progress = qBound(0.0, amount.toDouble(), 1.0);
      const QDateTime when = QDateTime::fromString(
          entry.value(QStringLiteral("unlockDate")).toString(), Qt::ISODateWithMs);
      state.unlockTime = state.unlocked && when.isValid() ? when.toSecsSinceEpoch() : 0;
      if (!progress.value(name).unlocked) progress.insert(name, state);
    }
  }

  EpicAchievementsResult parsed;
  QSet<QString> names;
  for (const QJsonValue& value : items) {
    const QJsonObject item = value.toObject().value(QStringLiteral("achievement")).toObject();
    const QString name = item.value(QStringLiteral("name")).toString();
    if (name.isEmpty() || name.size() > 180 || names.contains(name)) {
      return fail(EpicApiState::RemoteError, QStringLiteral("Epic sent unreadable achievements."));
    }
    names.insert(name);
    const Progress state = progress.value(name);
    // Epic gives each achievement a locked and an unlocked face; the one shown is the one
    // the player has reached, as in Epic's launcher.
    EpicAchievementRecord record{
        .apiName = name,
        .title = state.unlocked ? text(item, "unlockedDisplayName", "lockedDisplayName", 256)
                                : text(item, "lockedDisplayName", "unlockedDisplayName", 256),
        .description = state.unlocked
                           ? text(item, "unlockedDescription", "lockedDescription", 1500)
                           : text(item, "lockedDescription", "unlockedDescription", 1500),
        .iconUrl = iconUrl(state.unlocked
                               ? item.value(QStringLiteral("unlockedIconLink")).toString()
                               : item.value(QStringLiteral("lockedIconLink")).toString()),
        .unlocked = state.unlocked,
        .unlockTime = state.unlockTime,
        .rarity = qBound(0.0,
                         item.value(QStringLiteral("rarity"))
                             .toObject()
                             .value(QStringLiteral("percent"))
                             .toDouble(),
                         100.0),
        .hidden = item.value(QStringLiteral("hidden")).toBool(),
        .progress = state.unlocked ? 0.0 : state.progress * 100.0};
    if (record.title.isEmpty()) record.title = name.left(256);
    if (record.unlocked) ++parsed.unlocked;
    parsed.achievements.append(record);
  }
  if (result != nullptr) *result = parsed;
  return EpicApiState::Ready;
}

} // namespace EpicAchievementApi
