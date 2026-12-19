#include "library/FaugusGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

FaugusGameModel::FaugusGameModel(const QString& omakadeDatabasePath, QObject* parent)
    : CachedGameModel(QStringLiteral("faugus"), nullptr, parent) {
  connect(&m_scanWatcher, &QFutureWatcher<FaugusScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Faugus cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("faugus"), QStringLiteral("Loaded cached Faugus library"));
  }
}

FaugusGameModel::~FaugusGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int FaugusGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant FaugusGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

QHash<int, QByteArray> FaugusGameModel::roleNames() const { return GameRoles::names(); }

void FaugusGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("faugus_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].faugus.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void FaugusGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("faugus_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].faugus.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void FaugusGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = FaugusScanner::discoverRoots();
  setStatus(QStringLiteral("Scanning Faugus library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return FaugusScanner::scan(roots); }));
}

void FaugusGameModel::refreshFromRoots(const QStringList& roots) {
  applyScan(FaugusScanner::scan(roots));
}

bool FaugusGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS faugus_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "executable_path TEXT, runner TEXT, cover_path TEXT, hero_path TEXT, playtime_seconds "
          "INTEGER NOT NULL DEFAULT 0, flatpak INTEGER NOT NULL DEFAULT 0, favorite INTEGER NOT "
          "NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    return false;
  }
  bool hasWinePrefix = false;
  if (!query.exec(QStringLiteral("PRAGMA table_info(faugus_games)"))) return false;
  while (query.next()) {
    hasWinePrefix |= query.value(1).toString() == QStringLiteral("wine_prefix");
  }
  if (!hasWinePrefix &&
      !query.exec(QStringLiteral("ALTER TABLE faugus_games ADD COLUMN wine_prefix TEXT NOT NULL DEFAULT ''"))) {
    return false;
  }
  return query.exec(QStringLiteral(
      "CREATE TABLE IF NOT EXISTS source_state (source TEXT PRIMARY KEY, last_scan INTEGER, "
      "last_error TEXT, paths TEXT NOT NULL DEFAULT '')"));
}

void FaugusGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, executable_path, runner, cover_path, hero_path, "
          "playtime_seconds, flatpak, favorite, hidden, wine_prefix FROM faugus_games WHERE observed_at > 0 "
          "ORDER BY name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Faugus games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    FaugusGameRecord record{.gameId = query.value(0).toString(),
                            .title = query.value(1).toString(),
                            .executablePath = query.value(2).toString(),
                            .winePrefix = query.value(10).toString(),
                            .runner = query.value(3).toString(),
                            .coverPath = query.value(4).toString(),
                            .heroPath = query.value(5).toString(),
                            .playtimeSeconds = query.value(6).toLongLong(),
                            .flatpak = query.value(7).toBool()};
    const QString historyKey =
        !record.executablePath.isEmpty() ? record.executablePath : record.winePrefix;
    if (m_playSessions != nullptr && !historyKey.isEmpty()) {
      m_playSessions->observeImportedPlaytime(historyKey, record.playtimeSeconds);
    }
    loaded.append({.faugus = record,
                   .favorite = query.value(8).toBool(),
                   .hidden = query.value(9).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void FaugusGameModel::setPlaySessions(PlaySessionStore* playSessions) {
  m_playSessions = playSessions;
  if (m_playSessions != nullptr) {
    for (const Game& game : m_games) {
      const QString historyKey = !game.faugus.executablePath.isEmpty() ? game.faugus.executablePath
                                                                       : game.faugus.winePrefix;
      if (!historyKey.isEmpty()) {
        m_playSessions->observeImportedPlaytime(historyKey, game.faugus.playtimeSeconds);
      }
    }
  }
  connectPlaySessions({GameRoles::PlaytimeSeconds, GameRoles::Hours, GameRoles::Recent,
                       GameRoles::LastPlayed, GameRoles::PlaytimeProvenance});
  if (m_playSessions != nullptr && !m_games.isEmpty()) {
    emit dataChanged(index(0), index(static_cast<int>(m_games.size()) - 1),
                     {GameRoles::PlaytimeSeconds, GameRoles::Hours, GameRoles::Recent,
                      GameRoles::LastPlayed, GameRoles::PlaytimeProvenance});
  }
}

void FaugusGameModel::applyScan(const FaugusScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("faugus"), QStringLiteral("faugus_games"),
      QStringLiteral("Faugus scan interrupted; kept the cached library"),
      QStringLiteral("Could not update Faugus games"), result.incomplete, result.roots,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const FaugusGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO faugus_games(game_id, name, executable_path, runner, cover_path, "
              "hero_path, playtime_seconds, flatpak, wine_prefix, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, "
              "strftime('%s', 'now')) ON CONFLICT(game_id) DO UPDATE SET name = excluded.name, "
              "executable_path = excluded.executable_path, runner = excluded.runner, cover_path = "
              "excluded.cover_path, hero_path = excluded.hero_path, playtime_seconds = "
              "excluded.playtime_seconds, flatpak = excluded.flatpak, wine_prefix = excluded.wine_prefix, "
              "observed_at = excluded.observed_at"));
          query.addBindValue(game.gameId);
          query.addBindValue(game.title);
          query.addBindValue(game.executablePath);
          query.addBindValue(game.runner);
          query.addBindValue(game.coverPath);
          query.addBindValue(game.heroPath);
          query.addBindValue(game.playtimeSeconds);
          query.addBindValue(game.flatpak);
          query.addBindValue(game.winePrefix.isNull() ? QStringLiteral("") : game.winePrefix);
          okay = okay && query.exec();
        }
        return okay;
      },
      [this] { loadDatabase(); });
  if (!committed) {
    return;
  }
  setStatus(m_detected ? QStringLiteral("Imported %1 Faugus game(s)").arg(result.games.size())
                       : QStringLiteral("Faugus was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant FaugusGameModel::valueForRole(const Game& game, int role) const {
  const QString historyKey = !game.faugus.executablePath.isEmpty() ? game.faugus.executablePath
                                                                   : game.faugus.winePrefix;
  const qint64 importedSeconds = qint64(game.faugus.playtimeSeconds);
  if (role == GameRoles::Recent) {
    return PlaySessionStore::displayedSeconds(m_playSessions, historyKey, importedSeconds) > 0 ||
           PlaySessionStore::displayedLastPlayed(m_playSessions, historyKey, 0) > 0;
  }
  if (const QVariant tracked = GameModelUtils::trackedPlaytimeRole(
          m_playSessions, historyKey, role, importedSeconds, 0, importedSeconds);
      tracked.isValid()) {
    return tracked;
  }
  switch (role) {
  case GameRoles::Title:
    return game.faugus.title;
  case GameRoles::Subtitle:
    return game.faugus.runner.isEmpty() ? QStringLiteral("Faugus")
                                        : QStringLiteral("Faugus · %1").arg(game.faugus.runner);
  case GameRoles::Description:
    return QStringLiteral("Configured and managed by Faugus.");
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
    return game.faugus.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.faugus.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.faugus.coverPath);
  case GameRoles::HeroPath:
    return GameModelUtils::localFileUrl(game.faugus.heroPath);
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
    return historyKey;
  case GameRoles::Source:
    return QStringLiteral("Faugus");
  case GameRoles::Flatpak:
    return game.faugus.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  default:
    return {};
  }
}
