#include "library/Rpcs3GameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

QStringList Rpcs3GameModel::ps3Folders(const QStringList& encoded) {
  return GameModelUtils::matchingRomFolders(
      encoded, {QStringLiteral("ps3"), QStringLiteral("playstation 3")});
}

Rpcs3GameModel::Rpcs3GameModel(const QString& omakadeDatabasePath, PlaySessionStore* playSessions,
                               QObject* parent)
    : CachedGameModel(QStringLiteral("rpcs3"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<Rpcs3ScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("RPCS3 cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("rpcs3"), QStringLiteral("Loaded cached RPCS3 games"));
    m_detected = Rpcs3Scanner::rpcs3Installed() || !m_detectedPaths.isEmpty();
  }
}

Rpcs3GameModel::~Rpcs3GameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int Rpcs3GameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant Rpcs3GameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void Rpcs3GameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("rpcs3_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].rpcs3.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void Rpcs3GameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("rpcs3_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].rpcs3.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void Rpcs3GameModel::setConfiguredRomFolders(const QStringList& encoded) {
  m_configuredFolders = ps3Folders(encoded);
}

void Rpcs3GameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = Rpcs3Scanner::discoverConfigRoots();
  const QStringList folders = m_configuredFolders;
  setStatus(QStringLiteral("Scanning RPCS3 library"));
  m_scanWatcher.setFuture(
      QtConcurrent::run([roots, folders] { return Rpcs3Scanner::scan(roots, folders); }));
}

void Rpcs3GameModel::refreshFromRoots(const QStringList& roots, const QStringList& userRoots) {
  applyScan(Rpcs3Scanner::scan(roots, userRoots));
}

bool Rpcs3GameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS rpcs3_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT NOT NULL, launch_target TEXT NOT NULL, title_id TEXT, category TEXT, "
          "cover_path TEXT, installed INTEGER NOT NULL DEFAULT 0, flatpak INTEGER NOT NULL "
          "DEFAULT 0, favorite INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, "
          "observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize RPCS3 cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize RPCS3 cache"));
}

void Rpcs3GameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, launch_target, title_id, category, cover_path, installed, "
          "flatpak, favorite, hidden FROM rpcs3_games WHERE observed_at > 0 ORDER BY name COLLATE "
          "NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached RPCS3 games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    const Rpcs3GameRecord record{.gameId = query.value(0).toString(),
                                 .titleId = query.value(4).toString(),
                                 .title = query.value(1).toString(),
                                 .path = query.value(2).toString(),
                                 .launchTarget = query.value(3).toString(),
                                 .category = query.value(5).toString(),
                                 .coverPath = query.value(6).toString(),
                                 .installed = query.value(7).toBool(),
                                 .flatpak = query.value(8).toBool()};
    loaded.append({.rpcs3 = record,
                   .favorite = query.value(9).toBool(),
                   .hidden = query.value(10).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void Rpcs3GameModel::applyScan(const Rpcs3ScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("rpcs3"), QStringLiteral("rpcs3_games"),
      QStringLiteral("RPCS3 scan interrupted; kept the cached library"),
      QStringLiteral("Could not update RPCS3 games"), result.incomplete, result.roots,
      result.warnings,
      [&](QSqlQuery& query) {
        bool okay = true;
        for (const Rpcs3GameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO rpcs3_games(game_id, name, path, launch_target, title_id, category, "
              "cover_path, installed, flatpak, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, "
              "strftime('%s', 'now')) ON CONFLICT(game_id) DO UPDATE SET name = excluded.name, "
              "path = excluded.path, launch_target = excluded.launch_target, title_id = "
              "excluded.title_id, category = excluded.category, cover_path = excluded.cover_path, "
              "installed = excluded.installed, flatpak = excluded.flatpak, observed_at = "
              "excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.launchTarget);
          query.addBindValue(game.titleId);
          query.addBindValue(game.category);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.installed);
          query.addBindValue(game.flatpak);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); },
      Rpcs3Scanner::rpcs3Installed() || !result.roots.isEmpty());
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 RPCS3 game(s)").arg(result.games.size())
                       : QStringLiteral("RPCS3 was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant Rpcs3GameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.rpcs3.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.rpcs3.title;
  case GameRoles::Subtitle:
    return game.rpcs3.category.isEmpty()
               ? QStringLiteral("RPCS3")
               : QStringLiteral("RPCS3 · %1").arg(game.rpcs3.category);
  case GameRoles::Description:
    return QStringLiteral("PlayStation 3 game launched through RPCS3.");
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
    return game.rpcs3.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.rpcs3.titleId.isEmpty() ? game.rpcs3.gameId : game.rpcs3.titleId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.rpcs3.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
    return game.rpcs3.path;
  case GameRoles::Source:
    return QStringLiteral("RPCS3");
  case GameRoles::LaunchTarget:
    return game.rpcs3.launchTarget;
  case GameRoles::Flatpak:
    return game.rpcs3.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("ps3");
  default:
    return {};
  }
}
