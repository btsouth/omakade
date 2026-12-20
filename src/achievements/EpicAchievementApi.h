#pragma once

#include <QByteArray>
#include <QLocale>
#include <QString>
#include <QUrl>
#include <QVector>

// Epic Games achievements, read through the same unofficial endpoints Legendary and Heroic
// use: Epic's account service for the sign-in, and the GraphQL endpoint of Epic's own
// launcher store for each game's achievements and the player's progress. Epic documents
// neither for outside use, so either can change without notice. This file only builds
// requests and reads replies; EpicAccountService makes the requests.

enum class EpicApiState {
  Ready,
  Offline,
  // The code or the stored sign-in was refused: the player has to sign in again.
  SignedOut,
  RateLimited,
  RemoteError,
};

// A signed-in Epic account. The access token lives only in memory; the refresh token and
// the account ID are what Secret Service keeps.
struct EpicSession {
  QByteArray accessToken;
  qint64 accessExpiresAt = 0;
  QByteArray refreshToken;
  qint64 refreshExpiresAt = 0;
  QString accountId;
  QString displayName;
};

struct EpicAchievementRecord {
  QString apiName;
  QString title;
  QString description;
  QString iconUrl;
  bool unlocked = false;
  qint64 unlockTime = 0;
  // Percent of players that have it, as Epic reports it; 0 when Epic gives none.
  double rarity = 0.0;
  bool hidden = false;
  // 0 to 100, for a locked achievement Epic counts progress on.
  double progress = 0.0;
};

struct EpicAchievementsResult {
  QVector<EpicAchievementRecord> achievements;
  int unlocked = 0;
};

namespace EpicAchievementApi {

inline constexpr qsizetype kMaximumResponseBytes = 4 * 1024 * 1024;
inline constexpr int kMaximumAchievements = 1000;

// The page that signs in to Epic and then shows the authorization code to paste back.
[[nodiscard]] QUrl loginUrl();
[[nodiscard]] QUrl tokenUrl();
// Ends an access token's session at Epic, used on sign-out.
[[nodiscard]] QUrl killSessionUrl(const QByteArray& accessToken);
[[nodiscard]] QUrl graphqlUrl();
[[nodiscard]] QByteArray clientAuthorization();
[[nodiscard]] QByteArray userAgent();

// The 32-character code from what the player pasted: the code alone, the JSON Epic's page
// shows, or a URL carrying `code=`. Empty when there is none.
[[nodiscard]] QString authorizationCode(const QString& pasted);
[[nodiscard]] bool validAccountId(const QString& accountId);
// Epic's locale form, such as `en-US`.
[[nodiscard]] QString locale(const QLocale& locale);

[[nodiscard]] QByteArray authorizationCodeBody(const QString& code);
[[nodiscard]] QByteArray refreshBody(const QByteArray& refreshToken);
[[nodiscard]] EpicApiState classifyHttpResponse(int statusCode, bool networkError);
// A token reply. On success `session` holds the new tokens and their expiry, counted from
// `now`. Otherwise `error` says why in words the player can act on.
[[nodiscard]] EpicApiState parseSession(const QByteArray& json, qint64 now, EpicSession* session,
                                        QString* error = nullptr);

// What Secret Service keeps: the refresh token, its expiry and the account ID.
[[nodiscard]] QByteArray storedSecret(const EpicSession& session);
// The session a stored secret describes, without an access token. Empty when unreadable.
[[nodiscard]] EpicSession sessionFromSecret(const QByteArray& secret);

[[nodiscard]] QByteArray definitionsRequest(const QString& sandboxId, const QString& locale);
[[nodiscard]] QByteArray playerRequest(const QString& accountId, const QString& sandboxId);
// The game's achievements from the definitions reply, with the player's unlocks and
// progress from the player reply laid over them. A game Epic lists no achievements for is
// Ready with an empty list.
[[nodiscard]] EpicApiState parseAchievements(const QByteArray& definitions,
                                             const QByteArray& player,
                                             EpicAchievementsResult* result,
                                             QString* error = nullptr);
// The image URL, when it is on Epic's achievement image host; otherwise empty.
[[nodiscard]] QString iconUrl(const QString& value);

} // namespace EpicAchievementApi
