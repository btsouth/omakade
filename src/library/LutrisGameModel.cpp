#include "library/LutrisGameModel.h"

#include "library/GameRoles.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

LutrisGameModel::LutrisGameModel(const QString& omakadeDatabasePath, QObject* parent)
    : CachedGameModel(QStringLiteral("lutris"), nullptr, parent) {
  connect(&m_scanWatcher, &QFutureWatcher<LutrisScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Lutris cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("lutris"), QStringLiteral("Loaded cached Lutris library"));
  }
}

LutrisGameModel::~LutrisGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int LutrisGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant LutrisGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

QHash<int, QByteArray> LutrisGameModel::roleNames() const { return GameRoles::names(); }

void LutrisGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("lutris_games"), QStringLiteral("id"),
               QStringLiteral("favorite"), m_games[row].lutris.id, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void LutrisGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("lutris_games"), QStringLiteral("id"), QStringLiteral("hidden"),
               m_games[row].lutris.id, m_games[row].hidden, GameRoles::Hidden);
  }
}

void LutrisGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList paths = LutrisScanner::discoverDatabases();
  setStatus(QStringLiteral("Scanning Lutris library"));
  m_scanWatcher.setFuture(QtConcurrent::run([paths] { return LutrisScanner::scan(paths); }));
}

void LutrisGameModel::refreshFromDatabases(const QStringList& paths) {
  applyScan(LutrisScanner::scan(paths));
}

bool LutrisGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS lutris_games (id TEXT PRIMARY KEY, slug TEXT NOT NULL, name "
          "TEXT NOT NULL, runner TEXT, directory TEXT, platform TEXT, year INTEGER NOT NULL "
          "DEFAULT 0, last_played INTEGER NOT NULL DEFAULT 0, playtime_minutes INTEGER NOT NULL "
          "DEFAULT 0, cover_path TEXT, flatpak INTEGER NOT NULL DEFAULT 0, favorite INTEGER NOT "
          "NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    return false;
  }
  bool hasWinePrefix = false;
  if (!query.exec(QStringLiteral("PRAGMA table_info(lutris_games)"))) return false;
  while (query.next()) {
    hasWinePrefix |= query.value(1).toString() == QStringLiteral("wine_prefix");
  }
  if (!hasWinePrefix &&
      !query.exec(QStringLiteral("ALTER TABLE lutris_games ADD COLUMN wine_prefix TEXT NOT NULL DEFAULT ''"))) {
    return false;
  }
  return ensureSourceStateTable({}, true);
}

void LutrisGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT id, slug, name, runner, directory, platform, year, last_played, "
          "playtime_minutes, cover_path, flatpak, favorite, hidden, wine_prefix FROM lutris_games WHERE "
          "observed_at > 0 ORDER BY name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Lutris games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    LutrisGameRecord record{.id = query.value(0).toString(),
                            .slug = query.value(1).toString(),
                            .title = query.value(2).toString(),
                            .runner = query.value(3).toString(),
                            .installPath = query.value(4).toString(),
                            .winePrefix = query.value(13).toString(),
                            .platform = query.value(5).toString(),
                            .coverPath = query.value(9).toString(),
                            .year = query.value(6).toInt(),
                            .lastPlayed = query.value(7).toLongLong(),
                            .playtimeMinutes = query.value(8).toInt(),
                            .flatpak = query.value(10).toBool()};
    const QString historyKey =
        !record.installPath.isEmpty() ? record.installPath : record.winePrefix;
    if (m_playSessions != nullptr && !historyKey.isEmpty()) {
      m_playSessions->observeImportedPlaytime(historyKey, qint64(record.playtimeMinutes) * 60);
    }
    loaded.append({.lutris = record,
                   .favorite = query.value(11).toBool(),
                   .hidden = query.value(12).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.id, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.id, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void LutrisGameModel::setPlaySessions(PlaySessionStore* playSessions) {
  m_playSessions = playSessions;
  if (m_playSessions != nullptr) {
    for (const Game& game : m_games) {
      const QString historyKey =
          !game.lutris.installPath.isEmpty() ? game.lutris.installPath : game.lutris.winePrefix;
      if (!historyKey.isEmpty()) {
        m_playSessions->observeImportedPlaytime(historyKey,
                                                qint64(game.lutris.playtimeMinutes) * 60);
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

void LutrisGameModel::applyScan(const LutrisScanResult& result) {
  const bool committed = commitScan(
      QStringLiteral("lutris"), QStringLiteral("lutris_games"),
      QStringLiteral("Lutris scan interrupted; kept the cached library"),
      QStringLiteral("Could not update Lutris games"), result.incomplete, result.databasePaths,
      result.warnings, [&](QSqlQuery& query) {
        bool okay = true;
        for (const LutrisGameRecord& game : result.games) {
          query.prepare(QStringLiteral(
              "INSERT INTO lutris_games(id, slug, name, runner, directory, platform, year, "
              "last_played, playtime_minutes, cover_path, flatpak, wine_prefix, observed_at) VALUES(?, ?, ?, ?, "
              "?, ?, ?, ?, ?, ?, ?, ?, strftime('%s', 'now')) ON CONFLICT(id) DO UPDATE SET slug = "
              "excluded.slug, name = excluded.name, runner = excluded.runner, directory = "
              "excluded.directory, platform = excluded.platform, year = excluded.year, last_played "
              "= excluded.last_played, playtime_minutes = excluded.playtime_minutes, cover_path = "
              "excluded.cover_path, flatpak = excluded.flatpak, wine_prefix = excluded.wine_prefix, "
              "observed_at = excluded.observed_at"));
          query.addBindValue(game.id);
          query.addBindValue(game.slug);
          query.addBindValue(game.title);
          query.addBindValue(game.runner);
          query.addBindValue(game.installPath);
          query.addBindValue(game.platform);
          query.addBindValue(game.year);
          query.addBindValue(game.lastPlayed);
          query.addBindValue(game.playtimeMinutes);
          query.addBindValue(game.coverPath);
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
  setStatus(m_detected ? QStringLiteral("Imported %1 Lutris game(s)").arg(result.games.size())
                       : QStringLiteral("Lutris was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant LutrisGameModel::valueForRole(const Game& game, int role) const {
  const QString historyKey = !game.lutris.installPath.isEmpty() ? game.lutris.installPath
                                                                : game.lutris.winePrefix;
  const qint64 importedSeconds = qint64(game.lutris.playtimeMinutes) * 60;
  if (const QVariant tracked = GameModelUtils::trackedPlaytimeRole(
          m_playSessions, historyKey, role, importedSeconds, game.lutris.lastPlayed,
          importedSeconds);
      tracked.isValid()) {
    return tracked;
  }
  switch (role) {
  case GameRoles::Title:
    return game.lutris.title;
  case GameRoles::Subtitle:
    return game.lutris.runner.isEmpty() ? QStringLiteral("Lutris")
                                        : QStringLiteral("Lutris · %1").arg(game.lutris.runner);
  case GameRoles::Description:
    return QStringLiteral("Installed locally through Lutris.");
  case GameRoles::Progress:
  case GameRoles::AchievementsUnlocked:
  case GameRoles::AchievementsTotal:
    return 0;
  case GameRoles::Favorite:
    return game.favorite;
  case GameRoles::AccentStart:
    return game.accentStart;
  case GameRoles::AccentEnd:
    return game.accentEnd;
  case GameRoles::CoverMark:
    return game.lutris.title.left(1).toUpper();
  case GameRoles::Year:
    return game.lutris.year;
  case GameRoles::AppId:
    return game.lutris.id;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.lutris.coverPath);
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
    return historyKey;
  case GameRoles::Source:
    return QStringLiteral("Lutris");
  case GameRoles::Flatpak:
    return game.lutris.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  default:
    return {};
  }
}
