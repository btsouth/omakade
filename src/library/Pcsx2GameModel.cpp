#include "library/Pcsx2GameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

Pcsx2GameModel::Pcsx2GameModel(const QString& omakadeDatabasePath, PlaySessionStore* playSessions,
                               QObject* parent)
    : CachedGameModel(QStringLiteral("pcsx2"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<Pcsx2ScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("PCSX2 cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("pcsx2"), QStringLiteral("Loaded cached PCSX2 games"));
  }
}

Pcsx2GameModel::~Pcsx2GameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int Pcsx2GameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant Pcsx2GameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void Pcsx2GameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("pcsx2_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].pcsx2.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void Pcsx2GameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("pcsx2_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].pcsx2.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void Pcsx2GameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = Pcsx2Scanner::discoverRoots();
  setStatus(QStringLiteral("Scanning PCSX2 library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return Pcsx2Scanner::scan(roots); }));
}

void Pcsx2GameModel::refreshFromRoots(const QStringList& roots) {
  applyScan(Pcsx2Scanner::scan(roots));
}

bool Pcsx2GameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS pcsx2_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT NOT NULL, serial TEXT, region TEXT, cover_path TEXT, last_played INTEGER NOT "
          "NULL DEFAULT 0, playtime_seconds INTEGER NOT NULL DEFAULT 0, is_elf INTEGER NOT NULL "
          "DEFAULT 0, flatpak INTEGER NOT NULL DEFAULT 0, favorite INTEGER NOT NULL DEFAULT 0, "
          "hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize PCSX2 cache"), query.lastError().text());
    return false;
  }
  if (!ensureColumn(QStringLiteral("pcsx2_games"), QStringLiteral("is_elf"),
                    QStringLiteral("INTEGER NOT NULL DEFAULT 0"),
                    QStringLiteral("Could not migrate PCSX2 cache"))) {
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize PCSX2 cache"), true,
                                QStringLiteral("Could not migrate PCSX2 cache"));
}

void Pcsx2GameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, serial, region, cover_path, last_played, playtime_seconds, "
          "is_elf, flatpak, favorite, hidden FROM pcsx2_games WHERE observed_at > 0 ORDER BY name "
          "COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached PCSX2 games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    Pcsx2GameRecord record{.gameId = query.value(0).toString(),
                           .title = query.value(1).toString(),
                           .path = query.value(2).toString(),
                           .serial = query.value(3).toString(),
                           .coverPath = query.value(5).toString(),
                           .region = query.value(4).toString(),
                           .playtimeSeconds = query.value(7).toLongLong(),
                           .lastPlayed = query.value(6).toLongLong(),
                           .isElf = query.value(8).toBool(),
                           .flatpak = query.value(9).toBool()};
    if (m_playSessions != nullptr) {
      m_playSessions->observeImportedPlaytime(record.path, record.playtimeSeconds);
    }
    loaded.append({.pcsx2 = record,
                   .favorite = query.value(10).toBool(),
                   .hidden = query.value(11).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void Pcsx2GameModel::applyScan(const Pcsx2ScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("pcsx2"), QStringLiteral("pcsx2_games"),
      QStringLiteral("PCSX2 scan interrupted; kept the cached library"),
      QStringLiteral("Could not update PCSX2 games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const Pcsx2GameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO pcsx2_games(game_id, name, path, serial, region, cover_path, "
              "last_played, playtime_seconds, is_elf, flatpak, observed_at) VALUES(?, ?, ?, ?, ?, "
              "?, ?, ?, ?, ?, strftime('%s', 'now')) ON CONFLICT(game_id) DO UPDATE SET name = "
              "excluded.name, path = excluded.path, serial = excluded.serial, region = "
              "excluded.region, cover_path = excluded.cover_path, last_played = "
              "excluded.last_played, playtime_seconds = excluded.playtime_seconds, is_elf = "
              "excluded.is_elf, flatpak = excluded.flatpak, observed_at = excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.path);
          query.addBindValue(game.serial);
          query.addBindValue(game.region);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.lastPlayed);
          query.addBindValue(game.playtimeSeconds);
          query.addBindValue(game.isElf);
          query.addBindValue(game.flatpak);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); });
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 PCSX2 game(s)").arg(result.games.size())
                       : QStringLiteral("PCSX2 was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant Pcsx2GameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime = GameModelUtils::trackedPlaytimeRole(
          m_playSessions, game.pcsx2.path, role, game.pcsx2.playtimeSeconds,
          game.pcsx2.lastPlayed, game.pcsx2.playtimeSeconds);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.pcsx2.title;
  case GameRoles::Subtitle:
    return game.pcsx2.region.isEmpty() ? QStringLiteral("PCSX2")
                                       : QStringLiteral("PCSX2 · %1").arg(game.pcsx2.region);
  case GameRoles::Description:
    return QStringLiteral("PlayStation 2 game launched through PCSX2.");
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
    return game.pcsx2.title.left(1).toUpper();
  case GameRoles::AppId:
    // Launch key: PCSX2 boots by disc path; serial stays in Runner for display.
    return QStringLiteral("path:%1").arg(game.pcsx2.path);
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.pcsx2.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
    return QString{};
  case GameRoles::InstallPath:
    return game.pcsx2.path;
  case GameRoles::Source:
    return QStringLiteral("PCSX2");
  case GameRoles::Runner:
    return game.pcsx2.serial;
  case GameRoles::LaunchTarget:
    return game.pcsx2.isElf ? QStringLiteral("elf") : QStringLiteral("disc");
  case GameRoles::Flatpak:
    return game.pcsx2.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return QStringLiteral("ps2");
  default:
    return {};
  }
}
