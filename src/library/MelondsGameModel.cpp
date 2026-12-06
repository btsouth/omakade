#include "library/MelondsGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

QStringList MelondsGameModel::dsFolders(const QStringList& encoded) {
  return GameModelUtils::matchingRomFolders(
      encoded, {QStringLiteral("ds"), QStringLiteral("nds"), QStringLiteral("dsi")});
}

MelondsGameModel::MelondsGameModel(const QString& omakadeDatabasePath,
                                   PlaySessionStore* playSessions, QObject* parent)
    : CachedGameModel(QStringLiteral("melonds"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<MelondsScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("melonDS cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("melonds"), QStringLiteral("Loaded cached DS games"));
    if (m_lastScan > 0 || !m_detectedPaths.isEmpty() || !m_errorText.isEmpty()) {
      m_detected = MelondsScanner::melondsInstalled() || !m_detectedPaths.isEmpty();
    }
  }
}

MelondsGameModel::~MelondsGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int MelondsGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant MelondsGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void MelondsGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("melonds_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].melonds.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void MelondsGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("melonds_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].melonds.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void MelondsGameModel::setConfiguredRomFolders(const QStringList& encoded) {
  m_configuredFolders = dsFolders(encoded);
}

void MelondsGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList folders = m_configuredFolders;
  const QStringList configRoots = MelondsScanner::discoverConfigRoots();
  setStatus(folders.isEmpty() ? QStringLiteral("No DS ROM folder is configured")
                              : QStringLiteral("Scanning DS ROM folders"));
  m_scanWatcher.setFuture(QtConcurrent::run(
      [folders, configRoots] { return MelondsScanner::scan(folders, configRoots); }));
}

void MelondsGameModel::refreshFromFolders(const QStringList& folders) {
  applyScan(MelondsScanner::scan(folders, MelondsScanner::discoverConfigRoots()));
}

bool MelondsGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS melonds_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, game_code TEXT, platform TEXT, cover_path TEXT, dsi INTEGER NOT NULL DEFAULT "
          "0, dsi_ware INTEGER NOT NULL DEFAULT 0, homebrew INTEGER NOT NULL DEFAULT 0, flatpak "
          "INTEGER NOT NULL DEFAULT 0, flatpak_app_id TEXT NOT NULL DEFAULT '', favorite INTEGER "
          "NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize melonDS cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize melonDS cache"));
}

void MelondsGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, game_code, platform, cover_path, dsi, dsi_ware, homebrew, "
          "flatpak, flatpak_app_id, favorite, hidden FROM melonds_games WHERE observed_at > 0 "
          "ORDER BY name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached DS games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    const MelondsGameRecord record{.gameId = query.value(0).toString(),
                                   .gameCode = query.value(3).toString(),
                                   .title = query.value(1).toString(),
                                   .path = query.value(2).toString(),
                                   .platform = query.value(4).toString(),
                                   .coverPath = query.value(5).toString(),
                                   .dsi = query.value(6).toBool(),
                                   .dsiWare = query.value(7).toBool(),
                                   .homebrew = query.value(8).toBool(),
                                   .flatpak = query.value(9).toBool(),
                                   .flatpakAppId = query.value(10).toString()};
    loaded.append({.melonds = record,
                   .favorite = query.value(11).toBool(),
                   .hidden = query.value(12).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void MelondsGameModel::applyScan(const MelondsScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("melonds"), QStringLiteral("melonds_games"),
      QStringLiteral("DS scan interrupted; kept the cached library"),
      QStringLiteral("Could not update DS games"), result.incomplete, result.folders,
      result.warnings,
      [&](QSqlQuery& query) {
        bool okay = true;
        for (const MelondsGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO melonds_games(game_id, name, path, game_code, platform, cover_path, "
              "dsi, dsi_ware, homebrew, flatpak, flatpak_app_id, observed_at) VALUES(?, ?, ?, ?, "
              "?, ?, ?, ?, ?, ?, ?, strftime('%s', 'now')) ON CONFLICT(game_id) DO UPDATE SET "
              "name = excluded.name, path = excluded.path, game_code = excluded.game_code, "
              "platform = excluded.platform, cover_path = excluded.cover_path, dsi = excluded.dsi, "
              "dsi_ware = excluded.dsi_ware, homebrew = excluded.homebrew, flatpak = "
              "excluded.flatpak, flatpak_app_id = excluded.flatpak_app_id, observed_at = "
              "excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.gameCode);
          query.addBindValue(game.platform);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.dsi);
          query.addBindValue(game.dsiWare);
          query.addBindValue(game.homebrew);
          query.addBindValue(game.flatpak);
          query.addBindValue(game.flatpakAppId.isNull() ? QStringLiteral("") : game.flatpakAppId);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); },
      MelondsScanner::melondsInstalled() || !result.folders.isEmpty());
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 DS game(s)").arg(result.games.size())
                       : QStringLiteral("No DS ROM folder is configured"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant MelondsGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.melonds.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.melonds.title;
  case GameRoles::Subtitle:
    return QStringLiteral("melonDS");
  case GameRoles::Description:
    // The console and the kind of dump are the header's own answers, so the description says what
    // melonDS will actually run rather than assuming every file is a plain DS release.
    return game.melonds.homebrew
               ? QStringLiteral("Homebrew %1 dump played through melonDS.").arg(game.melonds.platform)
               : QStringLiteral("Nintendo %1 game played through melonDS.")
                     .arg(game.melonds.platform);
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
    return game.melonds.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.melonds.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.melonds.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.melonds.path;
  case GameRoles::Source:
    return QStringLiteral("melonDS");
  case GameRoles::Runner:
    return game.melonds.flatpakAppId;
  case GameRoles::Flatpak:
    return game.melonds.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("ds");
  default:
    return {};
  }
}
