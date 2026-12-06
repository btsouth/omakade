#include "library/LichiiGameModel.h"

#include "library/GameRoles.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

LichiiGameModel::LichiiGameModel(const QString& omakadeDatabasePath, PlaySessionStore* playSessions,
                                 QObject* parent)
    : CachedGameModel(QStringLiteral("lichii"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed, GameRoles::Recent});
  connect(&m_scanWatcher, &QFutureWatcher<LichiiScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Lichii cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("lichii"), QStringLiteral("Loaded cached Lichii games"));
  }
}

LichiiGameModel::~LichiiGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int LichiiGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant LichiiGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void LichiiGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("lichii_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].lichii.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void LichiiGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("lichii_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].lichii.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void LichiiGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QVector<LichiiInstall> installs = LichiiScanner::discoverInstalls();
  setStatus(QStringLiteral("Scanning Lichii library"));
  m_scanWatcher.setFuture(QtConcurrent::run([installs] { return LichiiScanner::scan(installs); }));
}

void LichiiGameModel::refreshFromInstalls(const QVector<LichiiInstall>& installs) {
  applyScan(LichiiScanner::scan(installs));
}

bool LichiiGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS lichii_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, title_id TEXT, cover_path TEXT, playtime_seconds INTEGER NOT NULL DEFAULT 0, "
          "last_played INTEGER NOT NULL DEFAULT 0, favorite INTEGER NOT NULL DEFAULT 0, hidden "
          "INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize Lichii cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize Lichii cache"));
}

void LichiiGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, title_id, cover_path, playtime_seconds, last_played, "
          "favorite, hidden FROM lichii_games WHERE observed_at > 0 ORDER BY name COLLATE "
          "NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Lichii games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    LichiiGameRecord record{.gameId = query.value(0).toString(),
                            .titleId = query.value(3).toString(),
                            .title = query.value(1).toString(),
                            .path = query.value(2).toString(),
                            .coverPath = query.value(4).toString(),
                            .playtimeSeconds = query.value(5).toLongLong(),
                            .lastPlayed = query.value(6).toLongLong()};
    if (m_playSessions != nullptr) {
      m_playSessions->observeImportedPlaytime(record.path, record.playtimeSeconds);
    }
    loaded.append({.lichii = record,
                   .favorite = query.value(7).toBool(),
                   .hidden = query.value(8).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void LichiiGameModel::applyScan(const LichiiScanResult& result) {
  m_detected = !result.roots.isEmpty();
  if ((result.incomplete && result.games.isEmpty()) ||
      (result.roots.isEmpty() && !m_games.isEmpty())) {
    setStatus(QStringLiteral("Lichii scan interrupted; kept the cached library"),
              result.warnings.join(QLatin1Char('\n')));
    return;
  }
  if (!m_database.transaction()) {
    setStatus(QStringLiteral("Could not update Lichii games"), m_database.lastError().text());
    return;
  }
  const qint64 scanTimestamp = QDateTime::currentSecsSinceEpoch();
  QSqlQuery query(m_database);
  // A scan that could not see every folder adds and updates what it found and keeps the
  // rest, so one unmounted drive does not hold back or hide the games on the others.
  bool okay = result.incomplete ||
              query.exec(QStringLiteral("UPDATE lichii_games SET observed_at = 0"));
  for (const LichiiGameRecord& game : result.games) {
    query.prepare(QStringLiteral(
        "INSERT INTO lichii_games(game_id, name, path, title_id, cover_path, playtime_seconds, "
        "last_played, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, strftime('%s', 'now')) ON "
        "CONFLICT(game_id) DO UPDATE SET name = excluded.name, path = excluded.path, title_id = "
        "excluded.title_id, cover_path = excluded.cover_path, playtime_seconds = "
        "excluded.playtime_seconds, last_played = excluded.last_played, observed_at = "
        "excluded.observed_at"));
    query.addBindValue(game.gameId);
    query.addBindValue(game.title);
    query.addBindValue(game.path);
    query.addBindValue(game.titleId);
    query.addBindValue(game.coverPath);
    query.addBindValue(game.playtimeSeconds);
    query.addBindValue(game.lastPlayed);
    okay = okay && query.exec();
  }
  okay = okay && saveSourceState(query, QStringLiteral("lichii"), scanTimestamp, result.warnings,
                                 result.roots);
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    setStatus(QStringLiteral("Could not update Lichii games"), query.lastError().text());
    return;
  }
  loadDatabase();
  m_detectedPaths = result.roots;
  m_lastScan = scanTimestamp;
  const QString imported = result.incomplete
                               ? QStringLiteral("Imported %1 Lichii game(s); kept games in "
                                                "folders that could not be read")
                               : QStringLiteral("Imported %1 Lichii game(s)");
  setStatus(m_detected ? imported.arg(result.games.size())
                       : QStringLiteral("Lichii was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant LichiiGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime = GameModelUtils::trackedPlaytimeRole(
          m_playSessions, game.lichii.path, role, game.lichii.playtimeSeconds,
          game.lichii.lastPlayed, game.lichii.playtimeSeconds);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.lichii.title;
  case GameRoles::Subtitle:
    return QStringLiteral("Lichii");
  case GameRoles::Description:
    return LichiiScanner::isSwitch2(game.lichii)
               ? QStringLiteral("Nintendo Switch 2 game launched through Lichii.")
               : QStringLiteral("Nintendo Switch game launched through Lichii.");
  case GameRoles::Progress:
  case GameRoles::AchievementsUnlocked:
  case GameRoles::AchievementsTotal:
  case GameRoles::Year:
    return 0;
  case GameRoles::Favorite:
    return game.favorite;
  case GameRoles::AccentStart:
    return game.accentStart;
  case GameRoles::AccentEnd:
    return game.accentEnd;
  case GameRoles::CoverMark:
    return game.lichii.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.lichii.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.lichii.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.lichii.path;
  case GameRoles::Source:
    return QStringLiteral("Lichii");
  case GameRoles::Flatpak:
    return false;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    // Switch 2 games share the Nintendo Switch console card until a console of
    // their own exists in the catalog.
    return QStringLiteral("switch");
  default:
    return {};
  }
}
