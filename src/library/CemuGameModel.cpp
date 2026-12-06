#include "library/CemuGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

CemuGameModel::CemuGameModel(const QString& omakadeDatabasePath, PlaySessionStore* playSessions,
                             QObject* parent)
    : CachedGameModel(QStringLiteral("cemu"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<CemuScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Cemu cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("cemu"), QStringLiteral("Loaded cached Cemu games"));
  }
}

CemuGameModel::~CemuGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int CemuGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant CemuGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void CemuGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("cemu_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].cemu.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void CemuGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("cemu_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].cemu.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void CemuGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = CemuScanner::discoverRoots();
  setStatus(QStringLiteral("Scanning Cemu library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return CemuScanner::scan(roots); }));
}

void CemuGameModel::refreshFromRoots(const QStringList& roots) {
  applyScan(CemuScanner::scan(roots));
}

bool CemuGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS cemu_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, title_id TEXT, cover_path TEXT, flatpak INTEGER NOT NULL DEFAULT 0, "
          "favorite INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at "
          "INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize Cemu cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize Cemu cache"));
}

void CemuGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, title_id, cover_path, flatpak, favorite, hidden FROM "
          "cemu_games WHERE observed_at > 0 ORDER BY name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Cemu games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    CemuGameRecord record{.gameId = query.value(0).toString(),
                          .titleId = query.value(3).toString(),
                          .title = query.value(1).toString(),
                          .path = query.value(2).toString(),
                          .coverPath = query.value(4).toString(),
                          .flatpak = query.value(5).toBool()};
    loaded.append({.cemu = record,
                   .favorite = query.value(6).toBool(),
                   .hidden = query.value(7).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void CemuGameModel::applyScan(const CemuScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("cemu"), QStringLiteral("cemu_games"),
      QStringLiteral("Cemu scan interrupted; kept the cached library"),
      QStringLiteral("Could not update Cemu games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const CemuGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO cemu_games(game_id, name, path, title_id, cover_path, flatpak, "
              "observed_at) VALUES(?, ?, ?, ?, ?, ?, strftime('%s', 'now')) ON CONFLICT(game_id) DO "
              "UPDATE SET name = excluded.name, path = excluded.path, title_id = excluded.title_id, "
              "cover_path = excluded.cover_path, flatpak = excluded.flatpak, observed_at = "
              "excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.titleId);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.flatpak);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); });
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 Cemu game(s)").arg(result.games.size())
                       : QStringLiteral("Cemu was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant CemuGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.cemu.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.cemu.title;
  case GameRoles::Subtitle:
    return QStringLiteral("Cemu");
  case GameRoles::Description:
    return QStringLiteral("Wii U game launched through Cemu.");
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
    return game.cemu.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.cemu.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.cemu.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.cemu.path;
  case GameRoles::Source:
    return QStringLiteral("Cemu");
  case GameRoles::Flatpak:
    return game.cemu.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("wiiu");
  default:
    return {};
  }
}
