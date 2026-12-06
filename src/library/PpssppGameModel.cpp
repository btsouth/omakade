#include "library/PpssppGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

QStringList PpssppGameModel::pspFolders(const QStringList& encoded) {
  return GameModelUtils::matchingRomFolders(
      encoded, {QStringLiteral("psp"), QStringLiteral("playstation portable")});
}

PpssppGameModel::PpssppGameModel(const QString& omakadeDatabasePath, PlaySessionStore* playSessions,
                                 QObject* parent)
    : CachedGameModel(QStringLiteral("ppsspp"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<PspScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("PPSSPP cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("ppsspp"), QStringLiteral("Loaded cached PPSSPP games"));
    m_detected = PpssppScanner::ppssppInstalled() || !m_detectedPaths.isEmpty();
  }
}

PpssppGameModel::~PpssppGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int PpssppGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant PpssppGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void PpssppGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("ppsspp_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].psp.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void PpssppGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("ppsspp_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].psp.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void PpssppGameModel::setConfiguredRomFolders(const QStringList& encoded) {
  m_configuredFolders = pspFolders(encoded);
}

void PpssppGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = PpssppScanner::discoverRoots();
  const QStringList folders = m_configuredFolders;
  setStatus(QStringLiteral("Scanning PPSSPP games"));
  m_scanWatcher.setFuture(
      QtConcurrent::run([roots, folders] { return PpssppScanner::scan(roots, folders); }));
}

void PpssppGameModel::refreshFromRoots(const QStringList& roots, const QStringList& userRoots) {
  applyScan(PpssppScanner::scan(roots, userRoots));
}

bool PpssppGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS ppsspp_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT NOT NULL, disc_id TEXT, disc_version TEXT, region TEXT, cover_path TEXT, "
          "homebrew INTEGER NOT NULL DEFAULT 0, flatpak INTEGER NOT NULL DEFAULT 0, favorite "
          "INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT "
          "NULL)"))) {
    setStatus(QStringLiteral("Could not initialize PPSSPP cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize PPSSPP cache"));
}

void PpssppGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, disc_id, disc_version, region, cover_path, homebrew, "
          "flatpak, favorite, hidden FROM ppsspp_games WHERE observed_at > 0 ORDER BY name COLLATE "
          "NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached PPSSPP games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    const PspGameRecord record{.gameId = query.value(0).toString(),
                               .title = query.value(1).toString(),
                               .path = query.value(2).toString(),
                               .discId = query.value(3).toString(),
                               .discVersion = query.value(4).toString(),
                               .region = query.value(5).toString(),
                               .coverPath = query.value(6).toString(),
                               .homebrew = query.value(7).toBool(),
                               .flatpak = query.value(8).toBool()};
    loaded.append({.psp = record,
                   .favorite = query.value(9).toBool(),
                   .hidden = query.value(10).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void PpssppGameModel::applyScan(const PspScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("ppsspp"), QStringLiteral("ppsspp_games"),
      QStringLiteral("PPSSPP scan interrupted; kept the cached library"),
      QStringLiteral("Could not update PPSSPP games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const PspGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO ppsspp_games(game_id, name, path, disc_id, disc_version, region, "
              "cover_path, homebrew, flatpak, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, "
              "strftime('%s', 'now')) ON CONFLICT(game_id) DO UPDATE SET name = excluded.name, "
              "path = excluded.path, disc_id = excluded.disc_id, disc_version = "
              "excluded.disc_version, region = excluded.region, cover_path = excluded.cover_path, "
              "homebrew = excluded.homebrew, flatpak = excluded.flatpak, observed_at = "
              "excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.discId);
          query.addBindValue(game.discVersion);
          query.addBindValue(game.region);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.homebrew);
          query.addBindValue(game.flatpak);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); },
      PpssppScanner::ppssppInstalled() || !result.roots.isEmpty());
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 PSP game(s)").arg(result.games.size())
                       : QStringLiteral("PPSSPP was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant PpssppGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.psp.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.psp.title;
  case GameRoles::Subtitle:
    return game.psp.region.isEmpty() ? QStringLiteral("PPSSPP")
                                     : QStringLiteral("PPSSPP · %1").arg(game.psp.region);
  case GameRoles::Description:
    return game.psp.homebrew ? QStringLiteral("PSP homebrew played through PPSSPP.")
                             : QStringLiteral("PlayStation Portable game played through PPSSPP.");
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
    return game.psp.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.psp.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.psp.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.psp.path;
  case GameRoles::Source:
    return QStringLiteral("PPSSPP");
  case GameRoles::Flatpak:
    return game.psp.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("psp");
  default:
    return {};
  }
}
