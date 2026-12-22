#include "library/LauncherGameModel.h"

#include "library/GameRoles.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QtConcurrent>

#include <algorithm>

namespace {
QByteArray encoded(const LauncherGameRecord& game) {
  QJsonObject obj{{"gameId", game.gameId},
                  {"title", game.title},
                  {"system", game.system},
                  {"subtitle", game.subtitle},
                  {"path", game.path},
                  {"serial", game.serial},
                  {"coverPath", game.coverPath},
                  {"heroPath", game.heroPath},
                  {"executable", game.executable},
                  {"arguments", QJsonArray::fromStringList(game.arguments)},
                  {"directory", game.directory},
                  {"desktopEntry", game.desktopEntry},
                  {"link", game.link},
                  {"keyboardOnly", game.keyboardOnly}};
  if (!game.matchExecutables.isEmpty()) {
    obj.insert(QStringLiteral("matchExecutables"), QJsonArray::fromStringList(game.matchExecutables));
  }
  if (game.playtimeSeconds >= 0) {
    obj.insert(QStringLiteral("playtimeSeconds"), game.playtimeSeconds);
  }
  if (game.lastPlayed > 0) {
    obj.insert(QStringLiteral("lastPlayed"), game.lastPlayed);
  }
  if (game.flatpak) {
    obj.insert(QStringLiteral("flatpak"), true);
  }
  return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

LauncherGameRecord decoded(const QByteArray& json) {
  const QJsonObject object = QJsonDocument::fromJson(json).object();
  QStringList arguments;
  for (const QJsonValue& value : object.value("arguments").toArray()) {
    arguments.append(value.toString());
  }
  QStringList matchExecutables;
  for (const QJsonValue& value : object.value("matchExecutables").toArray()) {
    const QString path = value.toString();
    if (!path.isEmpty()) matchExecutables.append(path);
  }
  const qint64 playtimeSeconds =
      object.contains(QStringLiteral("playtimeSeconds"))
          ? object.value(QStringLiteral("playtimeSeconds")).toVariant().toLongLong()
          : -1;
  return {.gameId = object.value("gameId").toString(),
          .title = object.value("title").toString(),
          .system = object.value("system").toString(),
          .subtitle = object.value("subtitle").toString(),
          .path = object.value("path").toString(),
          .serial = object.value("serial").toString(),
          .coverPath = object.value("coverPath").toString(),
          .heroPath = object.value("heroPath").toString(),
          .executable = object.value("executable").toString(),
          .arguments = arguments,
          .directory = object.value("directory").toString(),
          .matchExecutables = matchExecutables,
          .desktopEntry = object.value("desktopEntry").toString(),
          .link = object.value("link").toString(),
          .keyboardOnly = object.value("keyboardOnly").toBool(),
          .playtimeSeconds = playtimeSeconds,
          .lastPlayed = object.value(QStringLiteral("lastPlayed")).toVariant().toLongLong(),
          .flatpak = object.value(QStringLiteral("flatpak")).toBool()};
}

QString historyKeyFor(const QString& source, const LauncherGameRecord& record) {
  if (source == QLatin1String("Kyty") || source == QLatin1String("Epic Games")) return record.path;
  return record.gameId;
}
} // namespace

LauncherGameModel::LauncherGameModel(Definition definition, const QString& omakadeDatabasePath,
                                     PlaySessionStore* playSessions, QObject* parent)
    : CachedGameModel(definition.key, playSessions, parent), m_definition(std::move(definition)) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  connect(&m_scanWatcher, &QFutureWatcher<LauncherScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
  });
  if (openDatabase(omakadeDatabasePath,
                   QStringLiteral("%1 cache unavailable").arg(m_definition.source)) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(m_definition.key,
                    QStringLiteral("Loaded cached %1 games").arg(m_definition.source));
  }
}

LauncherGameModel::~LauncherGameModel() {
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int LauncherGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant LauncherGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

QStringList LauncherGameModel::gameIds() const {
  QStringList ids;
  for (const Game& game : m_games) {
    ids.append(game.record.gameId);
  }
  return ids;
}

QString LauncherGameModel::launchTarget(const LauncherGameRecord& game) {
  return QString::fromUtf8(
      QJsonDocument(QJsonObject{{"id", game.gameId},
                                {"executable", game.executable},
                                {"arguments", QJsonArray::fromStringList(game.arguments)},
                                {"directory", game.directory}})
          .toJson(QJsonDocument::Compact));
}

void LauncherGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, table(), QStringLiteral("game_id"), QStringLiteral("favorite"),
               m_games[row].record.gameId, m_games[row].favorite, GameRoles::Favorite);
  }
}

void LauncherGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, table(), QStringLiteral("game_id"), QStringLiteral("hidden"),
               m_games[row].record.gameId, m_games[row].hidden, GameRoles::Hidden);
  }
}

void LauncherGameModel::refresh() {
  if (m_scanWatcher.isRunning() || !m_definition.scan) {
    return;
  }
  m_scanning = true;
  setStatus(QStringLiteral("Scanning %1").arg(m_definition.source));
  m_scanWatcher.setFuture(QtConcurrent::run(m_definition.scan));
}

bool LauncherGameModel::ensureSchema() {
  const QString initError =
      QStringLiteral("Could not initialize the %1 cache").arg(m_definition.source);
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS %1 (game_id TEXT PRIMARY KEY, "
                                 "record TEXT NOT NULL, favorite INTEGER NOT NULL DEFAULT 0, "
                                 "hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)")
                      .arg(table()))) {
    setStatus(initError, query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(initError);
}

void LauncherGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral("SELECT record, favorite, hidden FROM %1 WHERE observed_at > 0")
                      .arg(table()))) {
    setStatus(QStringLiteral("Could not load cached %1 games").arg(m_definition.source),
              query.lastError().text());
    return;
  }
  while (query.next()) {
    const LauncherGameRecord record = decoded(query.value(0).toByteArray());
    if (record.gameId.isEmpty()) {
      continue;
    }
    if (m_playSessions != nullptr && record.playtimeSeconds >= 0) {
      const QString key = historyKeyFor(m_definition.source, record);
      if (!key.isEmpty()) m_playSessions->observeImportedPlaytime(key, record.playtimeSeconds);
    }
    loaded.append({.record = record,
                   .favorite = query.value(1).toBool(),
                   .hidden = query.value(2).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  if (m_achievementKey) {
    const QHash<QString, QPair<int, int>> summaries = achievementSummaries({});
    for (Game& game : loaded) {
      const QPair<int, int> summary = summaries.value(m_achievementKey(game.record));
      game.achievementsUnlocked = summary.first;
      game.achievementsTotal = summary.second;
    }
  }
  std::sort(loaded.begin(), loaded.end(), [](const Game& left, const Game& right) {
    return left.record.title.compare(right.record.title, Qt::CaseInsensitive) < 0;
  });
  // A rescan that finds the same games, in the same order, changes them in place. A reset
  // would tell the library nothing about which games changed, so a cover or title found by
  // the rescan would not reach a card already on screen.
  const bool sameGames =
      loaded.size() == m_games.size() &&
      std::equal(loaded.cbegin(), loaded.cend(), m_games.cbegin(),
                 [](const Game& left, const Game& right) {
                   return left.record.gameId == right.record.gameId;
                 });
  if (sameGames) {
    for (qsizetype row = 0; row < loaded.size(); ++row) {
      const Game& before = m_games.at(row);
      const Game& after = loaded.at(row);
      if (encoded(before.record) == encoded(after.record) && before.favorite == after.favorite &&
          before.hidden == after.hidden &&
          before.achievementsUnlocked == after.achievementsUnlocked &&
          before.achievementsTotal == after.achievementsTotal)
        continue;
      m_games[row] = after;
      const QModelIndex changed = index(static_cast<int>(row));
      emit dataChanged(changed, changed);
    }
    return;
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void LauncherGameModel::setAchievementSummaries(
    QString source, std::function<QString(const LauncherGameRecord&)> key) {
  m_achievementSource = std::move(source);
  m_achievementKey = std::move(key);
  reloadAchievementSummary();
}

QHash<QString, QPair<int, int>> LauncherGameModel::achievementSummaries(const QString& key) const {
  QHash<QString, QPair<int, int>> summaries;
  if (!m_database.isOpen() || m_achievementSource.isEmpty()) return summaries;
  QSqlQuery query(m_database);
  query.prepare(key.isEmpty() ? QStringLiteral("SELECT app_id, unlocked, total FROM "
                                               "achievement_summary WHERE source = ?")
                              : QStringLiteral("SELECT app_id, unlocked, total FROM "
                                               "achievement_summary WHERE source = ? AND app_id = ?"));
  query.addBindValue(m_achievementSource);
  if (!key.isEmpty()) query.addBindValue(key);
  if (!query.exec()) return summaries;
  while (query.next())
    summaries.insert(query.value(0).toString(), {query.value(1).toInt(), query.value(2).toInt()});
  return summaries;
}

void LauncherGameModel::reloadAchievementSummary(const QString& key) {
  if (!m_achievementKey) return;
  const QHash<QString, QPair<int, int>> summaries = achievementSummaries(key);
  for (qsizetype row = 0; row < m_games.size(); ++row) {
    Game& game = m_games[row];
    const QString gameKey = m_achievementKey(game.record);
    if (!key.isEmpty() && gameKey != key) continue;
    const QPair<int, int> summary = summaries.value(gameKey);
    // A refresh of one game reports even unchanged counts: its rarities or unlock dates may
    // have changed, and Stats recomputes on this notification.
    if (key.isEmpty() && game.achievementsUnlocked == summary.first &&
        game.achievementsTotal == summary.second)
      continue;
    game.achievementsUnlocked = summary.first;
    game.achievementsTotal = summary.second;
    const QModelIndex changed = index(static_cast<int>(row));
    emit dataChanged(changed, changed,
                     {GameRoles::Progress, GameRoles::AchievementsUnlocked,
                      GameRoles::AchievementsTotal});
  }
}

void LauncherGameModel::applyScan(const LauncherScanResult& result) {
  m_detected = !result.roots.isEmpty();
  // Default discovery can omit an unmounted folder entirely. Remember roots that held
  // cached games so that disappearance cannot turn a failed scan into an empty library.
  QStringList warnings = result.warnings;
  bool missingRoot = false;
  for (const QString& root : m_detectedPaths) {
    if (QFileInfo::exists(root)) continue;
    for (const Game& game : m_games) {
      if (game.record.path.startsWith(QDir::cleanPath(root) + QLatin1Char('/'))) {
        missingRoot = true;
        warnings.append(QStringLiteral("Game folder is unavailable: %1").arg(root));
        break;
      }
    }
  }
  // A game folder that went missing, such as an unmounted drive, keeps the cached library.
  if (missingRoot || result.incomplete || (result.roots.isEmpty() && !m_games.isEmpty() && !result.warnings.isEmpty())) {
    setStatus(QStringLiteral("%1 scan interrupted; kept the cached library").arg(m_definition.source),
              warnings.join(QLatin1Char('\n')));
    return;
  }
  if (!m_database.transaction()) {
    setStatus(QStringLiteral("Could not update %1 games").arg(m_definition.source),
              m_database.lastError().text());
    return;
  }
  const qint64 scanTimestamp = QDateTime::currentSecsSinceEpoch();
  QSqlQuery query(m_database);
  // Partial scans (e.g. hitting a scanner safety cap or skipping an oversized file) merge
  // newly discovered entries without marking unvisited cached games as absent.
  bool okay = result.partial || query.exec(QStringLiteral("UPDATE %1 SET observed_at = 0").arg(table()));
  for (const LauncherGameRecord& game : result.games) {
    query.prepare(QStringLiteral("INSERT INTO %1(game_id, record, observed_at) VALUES(?, ?, ?) "
                                 "ON CONFLICT(game_id) DO UPDATE SET record = excluded.record, "
                                 "observed_at = excluded.observed_at")
                      .arg(table()));
    query.addBindValue(game.gameId);
    query.addBindValue(QString::fromUtf8(encoded(game)));
    query.addBindValue(scanTimestamp);
    okay = okay && query.exec();
  }
  okay = okay && saveSourceState(query, m_definition.key, scanTimestamp, result.warnings,
                                 result.roots, /*nonNullEmptyPaths=*/false);
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    setStatus(QStringLiteral("Could not update %1 games").arg(m_definition.source),
              query.lastError().text());
    return;
  }
  loadDatabase();
  m_detectedPaths = result.roots;
  m_lastScan = scanTimestamp;
  setStatus(m_detected ? QStringLiteral("Found %1 %2 game(s)")
                             .arg(result.games.size())
                             .arg(m_definition.source)
                       : QStringLiteral("No %1 games were found").arg(m_definition.source),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant LauncherGameModel::valueForRole(const Game& game, int role) const {
  const LauncherGameRecord& record = game.record;
  const QString historyKey = historyKeyFor(m_definition.source, record);
  const qint64 fallbackSeconds = record.playtimeSeconds >= 0 ? record.playtimeSeconds : 0;
  if (const QVariant playtime = GameModelUtils::trackedPlaytimeRole(
          m_playSessions, historyKey, role, fallbackSeconds, record.lastPlayed,
          record.playtimeSeconds);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return record.title;
  case GameRoles::Subtitle:
    return record.subtitle;
  case GameRoles::Description:
    return m_definition.description;
  case GameRoles::Progress:
    return game.achievementsTotal > 0 ? (game.achievementsUnlocked * 100) / game.achievementsTotal
                                      : 0;
  case GameRoles::AchievementsUnlocked:
    return game.achievementsUnlocked;
  case GameRoles::AchievementsTotal:
    return game.achievementsTotal;
  case GameRoles::Year:
    return 0;
  case GameRoles::Favorite:
    return game.favorite;
  case GameRoles::AccentStart:
    return game.accentStart;
  case GameRoles::AccentEnd:
    return game.accentEnd;
  case GameRoles::CoverMark:
    return record.title.left(1).toUpper();
  case GameRoles::AppId:
    return record.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(record.coverPath);
  case GameRoles::HeroPath:
    return GameModelUtils::localFileUrl(record.heroPath);
  case GameRoles::LogoPath:
  case GameRoles::Runner:
    return QString{};
  case GameRoles::InstallPath:
    return record.path;
  case GameRoles::Source:
    return m_definition.source;
  case GameRoles::LaunchTarget:
    return m_launchTarget ? m_launchTarget(record) : launchTarget(record);
  case GameRoles::Flatpak:
    return record.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  case GameRoles::System:
    return record.system;
  case GameRoles::KeyboardOnly:
    return record.keyboardOnly;
  default:
    return {};
  }
}
