#include "library/Shadps4GameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

Shadps4GameModel::Shadps4GameModel(const QString& omakadeDatabasePath,
                                   PlaySessionStore* playSessions, QObject* parent)
    : CachedGameModel(QStringLiteral("shadps4"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<Shadps4ScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("shadPS4 cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("shadps4"), QStringLiteral("Loaded cached shadPS4 games"));
  }
}

Shadps4GameModel::~Shadps4GameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int Shadps4GameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant Shadps4GameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void Shadps4GameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("shadps4_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].shadps4.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void Shadps4GameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("shadps4_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].shadps4.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void Shadps4GameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = Shadps4Scanner::discoverRoots();
  setStatus(QStringLiteral("Scanning shadPS4 library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return Shadps4Scanner::scan(roots); }));
}

void Shadps4GameModel::refreshFromRoots(const QStringList& roots) {
  applyScan(Shadps4Scanner::scan(roots));
}

bool Shadps4GameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS shadps4_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, title_id TEXT, cover_path TEXT, hero_path TEXT, flatpak INTEGER NOT NULL "
          "DEFAULT 0, flatpak_app_id TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT "
          "0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize shadPS4 cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize shadPS4 cache"));
}

void Shadps4GameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, title_id, cover_path, hero_path, flatpak, "
          "flatpak_app_id, favorite, hidden FROM shadps4_games WHERE observed_at > 0 ORDER BY "
          "name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached shadPS4 games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    Shadps4GameRecord record{.gameId = query.value(0).toString(),
                             .titleId = query.value(3).toString(),
                             .title = query.value(1).toString(),
                             .path = query.value(2).toString(),
                             .coverPath = query.value(4).toString(),
                             .heroPath = query.value(5).toString(),
                             .flatpak = query.value(6).toBool(),
                             .flatpakAppId = query.value(7).toString()};
    loaded.append({.shadps4 = record,
                   .favorite = query.value(8).toBool(),
                   .hidden = query.value(9).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void Shadps4GameModel::applyScan(const Shadps4ScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("shadps4"), QStringLiteral("shadps4_games"),
      QStringLiteral("shadPS4 scan interrupted; kept the cached library"),
      QStringLiteral("Could not update shadPS4 games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const Shadps4GameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO shadps4_games(game_id, name, path, title_id, cover_path, hero_path, "
              "flatpak, flatpak_app_id, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, strftime('%s', "
              "'now')) ON CONFLICT(game_id) DO UPDATE SET name = excluded.name, path = excluded.path, "
              "title_id = excluded.title_id, cover_path = excluded.cover_path, hero_path = "
              "excluded.hero_path, flatpak = excluded.flatpak, flatpak_app_id = "
              "excluded.flatpak_app_id, observed_at = excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.titleId);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.heroPath);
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
  setStatus(m_detected ? QStringLiteral("Imported %1 shadPS4 game(s)").arg(result.games.size())
                       : QStringLiteral("shadPS4 was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant Shadps4GameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.shadps4.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.shadps4.title;
  case GameRoles::Subtitle:
    return QStringLiteral("shadPS4");
  case GameRoles::Description:
    return QStringLiteral("PlayStation 4 game launched through shadPS4.");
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
    return game.shadps4.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.shadps4.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.shadps4.coverPath);
  case GameRoles::HeroPath:
    return GameModelUtils::localFileUrl(game.shadps4.heroPath);
  case GameRoles::LogoPath:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.shadps4.path;
  case GameRoles::Source:
    return QStringLiteral("shadPS4");
  case GameRoles::Runner:
    return game.shadps4.flatpakAppId;
  case GameRoles::Flatpak:
    return game.shadps4.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("ps4");
  default:
    return {};
  }
}
