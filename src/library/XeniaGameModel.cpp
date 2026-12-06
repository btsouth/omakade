#include "library/XeniaGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

XeniaGameModel::XeniaGameModel(const QString& omakadeDatabasePath, PlaySessionStore* playSessions,
                               QObject* parent)
    : CachedGameModel(QStringLiteral("xenia"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed, GameRoles::Recent});
  connect(&m_scanWatcher, &QFutureWatcher<XeniaScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Xenia cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("xenia"), QStringLiteral("Loaded cached Xenia games"));
  }
}

XeniaGameModel::~XeniaGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int XeniaGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant XeniaGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void XeniaGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("xenia_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].xenia.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void XeniaGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("xenia_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].xenia.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void XeniaGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = XeniaScanner::discoverRoots();
  setStatus(QStringLiteral("Scanning Xenia library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return XeniaScanner::scan(roots); }));
}

void XeniaGameModel::refreshFromRoots(const QStringList& roots) {
  applyScan(XeniaScanner::scan(roots));
}

bool XeniaGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS xenia_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, title_id TEXT, cover_path TEXT, flatpak INTEGER NOT NULL DEFAULT 0, "
          "favorite INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at "
          "INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize Xenia cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize Xenia cache"));
}

void XeniaGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, title_id, cover_path, flatpak, favorite, hidden FROM "
          "xenia_games WHERE observed_at > 0 ORDER BY name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Xenia games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    XeniaGameRecord record{.gameId = query.value(0).toString(),
                           .titleId = query.value(3).toString(),
                           .title = query.value(1).toString(),
                           .path = query.value(2).toString(),
                           .coverPath = query.value(4).toString(),
                           .flatpak = query.value(5).toBool(),
                           .flatpakAppId = {}};
    loaded.append({.xenia = record,
                   .favorite = query.value(6).toBool(),
                   .hidden = query.value(7).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void XeniaGameModel::applyScan(const XeniaScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("xenia"), QStringLiteral("xenia_games"),
      QStringLiteral("Xenia scan interrupted; kept the cached library"),
      QStringLiteral("Could not update Xenia games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const XeniaGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO xenia_games(game_id, name, path, title_id, cover_path, flatpak, "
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
  setStatus(m_detected ? QStringLiteral("Imported %1 Xenia game(s)").arg(result.games.size())
                       : QStringLiteral("Xenia was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant XeniaGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.xenia.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.xenia.title;
  case GameRoles::Subtitle:
    return QStringLiteral("Xenia");
  case GameRoles::Description:
    return QStringLiteral("Xbox 360 game launched through Xenia.");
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
    return game.xenia.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.xenia.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.xenia.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.xenia.path;
  case GameRoles::Source:
    return QStringLiteral("Xenia");
  case GameRoles::Flatpak:
    return game.xenia.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("xbox360");
  default:
    return {};
  }
}
