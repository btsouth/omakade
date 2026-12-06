#include "library/RyujinxGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

RyujinxGameModel::RyujinxGameModel(const QString& omakadeDatabasePath,
                                   PlaySessionStore* playSessions, QObject* parent)
    : CachedGameModel(QStringLiteral("ryujinx"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<RyujinxScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Ryujinx cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("ryujinx"), QStringLiteral("Loaded cached Ryujinx games"));
  }
}

RyujinxGameModel::~RyujinxGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int RyujinxGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant RyujinxGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void RyujinxGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("ryujinx_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].ryujinx.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void RyujinxGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("ryujinx_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].ryujinx.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void RyujinxGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = RyujinxScanner::discoverRoots();
  setStatus(QStringLiteral("Scanning Ryujinx library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return RyujinxScanner::scan(roots); }));
}

void RyujinxGameModel::refreshFromRoots(const QStringList& roots) {
  applyScan(RyujinxScanner::scan(roots));
}

bool RyujinxGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS ryujinx_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, title_id TEXT, last_played INTEGER NOT NULL DEFAULT 0, playtime_seconds "
          "INTEGER NOT NULL DEFAULT 0, cover_path TEXT, flatpak INTEGER NOT NULL DEFAULT 0, "
          "flatpak_app_id TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT 0, hidden "
          "INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize Ryujinx cache"), query.lastError().text());
    return false;
  }
  if (!ensureSourceStateTable(QStringLiteral("Could not initialize Ryujinx cache"), true,
                              QStringLiteral("Could not migrate Ryujinx cache"))) {
    return false;
  }
  if (!ensureColumn(QStringLiteral("ryujinx_games"), QStringLiteral("flatpak_app_id"),
                    QStringLiteral("TEXT NOT NULL DEFAULT ''"),
                    QStringLiteral("Could not migrate Ryujinx cache"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "UPDATE ryujinx_games SET flatpak_app_id = 'io.github.ryubing.Ryujinx' "
          "WHERE flatpak = 1 AND flatpak_app_id = ''"))) {
    setStatus(QStringLiteral("Could not migrate Ryujinx cache"), query.lastError().text());
    return false;
  }
  return true;
}

void RyujinxGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral("SELECT game_id, name, path, title_id, cover_path, last_played, "
                                 "playtime_seconds, flatpak, flatpak_app_id, favorite, hidden FROM "
                                 "ryujinx_games WHERE observed_at > 0 ORDER BY name COLLATE "
                                 "NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Ryujinx games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    RyujinxGameRecord record{.gameId = query.value(0).toString(),
                             .titleId = query.value(3).toString(),
                             .title = query.value(1).toString(),
                             .path = query.value(2).toString(),
                             .coverPath = query.value(4).toString(),
                             .playtimeSeconds = query.value(6).toLongLong(),
                             .lastPlayed = query.value(5).toLongLong(),
                             .flatpak = query.value(7).toBool(),
                             .flatpakAppId = query.value(8).toString()};
    if (m_playSessions != nullptr) {
      m_playSessions->observeImportedPlaytime(record.path, record.playtimeSeconds);
    }
    loaded.append({.ryujinx = record,
                   .favorite = query.value(9).toBool(),
                   .hidden = query.value(10).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void RyujinxGameModel::applyScan(const RyujinxScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("ryujinx"), QStringLiteral("ryujinx_games"),
      QStringLiteral("Ryujinx scan interrupted; kept the cached library"),
      QStringLiteral("Could not update Ryujinx games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const RyujinxGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO ryujinx_games(game_id, name, path, title_id, cover_path, last_played, "
              "playtime_seconds, flatpak, flatpak_app_id, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, "
              "?, ?, strftime('%s', 'now')) ON CONFLICT(game_id) DO UPDATE SET name = "
              "excluded.name, path = excluded.path, title_id = excluded.title_id, cover_path = "
              "excluded.cover_path, last_played = excluded.last_played, playtime_seconds = "
              "excluded.playtime_seconds, flatpak = excluded.flatpak, flatpak_app_id = "
              "excluded.flatpak_app_id, observed_at = excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.titleId);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.lastPlayed);
          query.addBindValue(game.playtimeSeconds);
          query.addBindValue(game.flatpak);
          query.addBindValue(game.flatpakAppId.isNull() ? QStringLiteral("") : game.flatpakAppId);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); });
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 Ryujinx game(s)").arg(result.games.size())
                       : QStringLiteral("Ryujinx was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant RyujinxGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime = GameModelUtils::trackedPlaytimeRole(
          m_playSessions, game.ryujinx.path, role, game.ryujinx.playtimeSeconds,
          game.ryujinx.lastPlayed, game.ryujinx.playtimeSeconds);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.ryujinx.title;
  case GameRoles::Subtitle:
    return QStringLiteral("Ryujinx");
  case GameRoles::Description:
    return QStringLiteral("Nintendo Switch game launched through Ryujinx.");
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
    return game.ryujinx.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.ryujinx.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.ryujinx.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    // Ryujinx's positional argument must be a ROM file path, never a title id.
    return game.ryujinx.path;
  case GameRoles::Source:
    return QStringLiteral("Ryujinx");
  case GameRoles::Runner:
    return game.ryujinx.flatpakAppId;
  case GameRoles::Flatpak:
    return game.ryujinx.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("switch");
  default:
    return {};
  }
}
