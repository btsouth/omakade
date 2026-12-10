#include "library/HomeModel.h"
#include "library/GameRoles.h"
#include "library/ConsoleCatalog.h"
#include "library/UnifiedGameModel.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QTimer>
#include <QElapsedTimer>
#include <QDebug>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <utility>

namespace {
QString keyFor(const QString& source, const QString& runner, const QString& appId) {
  return QString::fromUtf8(
      QJsonDocument(QJsonArray{source, runner, appId}).toJson(QJsonDocument::Compact));
}

QString keyFor(const QVariantMap& game) {
  return keyFor(game.value("source").toString(), game.value("runner").toString(),
                game.value("appId").toString());
}
} // namespace

HomeModel::HomeModel(UnifiedGameModel* games, const QString& path, QObject* parent)
    : QObject(parent), m_games(games), m_connection(QUuid::createUuid().toString()) {
  m_database = QSqlDatabase::addDatabase("QSQLITE", m_connection);
  m_database.setDatabaseName(path.isEmpty() ? ":memory:" : path);
  if (!m_database.open())
    m_error = "Could not open Up next storage.";
  else {
    QSqlQuery query(m_database);
    if (!query.exec(
            "CREATE TABLE IF NOT EXISTS play_queue (source TEXT NOT NULL, runner TEXT NOT NULL, "
            "app_id TEXT NOT NULL, title TEXT NOT NULL, position INTEGER NOT NULL, "
            "PRIMARY KEY(source,runner,app_id))"))
      m_error = "Could not prepare Up next storage.";
  }
  connect(&m_watcher, &QFutureWatcher<Shelves>::finished, this, [this] {
    m_inFlight = false;
    const Shelves shelves = m_watcher.result();
    // A build finished in place or a pending row change means this snapshot may be stale.
    if (shelves.generation == m_generation && !m_cacheInvalid && !m_needsBuild &&
        m_dirtyRows.isEmpty()) {
      apply(shelves);
    } else if (!m_dirtyRows.isEmpty()) {
      m_needsBuild = true;
      m_rerun = true;
    }
    if (m_rerun) {
      m_rerun = false;
      if (m_active)
        backgroundRefresh();
    }
  });
  const auto invalidate = [this] {
    m_cacheInvalid = true;
    scheduleRefresh();
  };
  connect(games, &QAbstractItemModel::modelReset, this, invalidate);
  connect(games, &QAbstractItemModel::rowsInserted, this, invalidate);
  connect(games, &QAbstractItemModel::rowsRemoved, this, invalidate);
  connect(games, &QAbstractItemModel::layoutChanged, this, invalidate);
  connect(games, &QAbstractItemModel::dataChanged, this,
          [this](const QModelIndex& first, const QModelIndex& last) {
    // Invalidate even while Home is closed, so queue actions cannot use stale identities.
    if (!first.isValid() || !last.isValid()) m_cacheInvalid = true;
    else for (int row = first.row(); row <= last.row(); ++row) m_dirtyRows.insert(row);
    scheduleRefresh();
  });
}
HomeModel::~HomeModel() {
  // The build holds copies only; finishing it keeps the worker from outliving the model.
  m_watcher.waitForFinished();
  m_database.close();
  m_database = {};
  QSqlDatabase::removeDatabase(m_connection);
}
void HomeModel::setActive(bool value) {
  if (m_active == value) return;
  m_active = value;
  if (!value) return;
  // The first opening builds in place so Home never paints empty shelves. Later openings
  // recheck every row, as an explicit refresh does, and keep the current shelves on screen
  // while the new ones are built in the background.
  if (!m_hasShelves) {
    refresh();
    return;
  }
  m_cacheInvalid = true;
  m_needsBuild = true;
  scheduleRefresh();
}
void HomeModel::scheduleRefresh() {
  if (!m_active || m_refreshPending)
    return;
  m_refreshPending = true;
  QTimer::singleShot(0, this, [this] {
    m_refreshPending = false;
    if (m_active) backgroundRefresh();
  });
}
HomeModel::CachedGame HomeModel::readRank(int row) const {
  const auto index = m_games->index(row);
  if (index.data(GameRoles::IsPortal).toBool())
    return {};

  CachedGame game;
  game.source = index.data(GameRoles::Source).toString();
  game.identity = keyFor(game.source, index.data(GameRoles::Runner).toString(),
                         index.data(GameRoles::AppId).toString());
  if (index.data(GameRoles::Linked).toBool()) {
    for (const auto& member : m_games->installationIdentities(row))
      game.linkedIdentities.append(keyFor(member.toMap()));
  }
  game.hidden = index.data(GameRoles::Hidden).toBool();
  game.available = !game.hidden && m_games->hasLaunchableInstallation(row);
  if (game.available) {
    game.lastPlayed = index.data(GameRoles::LastPlayed).toLongLong();
    game.genres = index.data(GameRoles::Genres).toStringList();
    game.system = index.data(GameRoles::System).toString();
    game.collections = index.data(GameRoles::Collections).toStringList();
    game.status = index.data(GameRoles::CompletionStatus).toString();
    game.favorite = index.data(GameRoles::Favorite).toBool();
    game.rating = index.data(GameRoles::Rating).toDouble();
  }
  return game;
}

QVariantMap HomeModel::displayGame(int row) const {
  if (const auto cached = m_displayCache.constFind(row); cached != m_displayCache.cend())
    return cached.value();
  const auto index = m_games->index(row);
  const auto roles = m_games->roleNames();
  QVariantMap game;
  for (auto role = roles.cbegin(); role != roles.cend(); ++role)
    game.insert(QString::fromUtf8(role.value()), index.data(role.key()));
  game.insert(QStringLiteral("identity"), m_gameCache.at(row).identity);
  game.insert(QStringLiteral("available"), m_gameCache.at(row).available);
  m_displayCache.insert(row, game);
  return game;
}

bool HomeModel::updateCache(QSet<int>* patched) const {
  if (m_cacheInvalid || m_gameCache.size() != m_games->rowCount()) {
    m_gameCache.clear();
    m_displayCache.clear();
    m_gameCache.reserve(m_games->rowCount());
    for (int row = 0; row < m_games->rowCount(); ++row)
      m_gameCache.append(readRank(row));
    m_dirtyRows.clear();
    m_cacheInvalid = false;
    return true;
  }

  bool rankChanged = false;
  for (int row : std::as_const(m_dirtyRows)) {
    if (row < 0 || row >= m_gameCache.size())
      continue;
    m_displayCache.remove(row);
    auto fresh = readRank(row);
    auto& cached = m_gameCache[row];
    if (cached != fresh) {
      rankChanged = true;
      cached = std::move(fresh);
    } else if (patched && !cached.identity.isEmpty()) {
      patched->insert(row);
    }
  }
  m_dirtyRows.clear();
  return rankChanged;
}

QHash<QString, int> HomeModel::identityRows(const QVector<CachedGame>& cache) {
  QHash<QString, int> result;
  result.reserve(cache.size());
  for (int row = 0; row < cache.size(); ++row) {
    const auto& game = cache.at(row);
    if (game.identity.isEmpty())
      continue;
    for (const auto& identity : game.linkedIdentities)
      result.insert(identity, row);
    result.insert(game.identity, row);
  }
  return result;
}
QVariantList HomeModel::stored(bool* okay) const {
  QVariantList rows;
  if (okay)
    *okay = false;
  QSqlQuery query(m_database);
  if (!query.exec("SELECT source,runner,app_id,title FROM play_queue ORDER BY "
                  "position,source,runner,app_id"))
    return rows;
  if (okay)
    *okay = true;
  while (query.next())
    rows.append(QVariantMap{{"source", query.value(0)},
                            {"runner", query.value(1)},
                            {"appId", query.value(2)},
                            {"title", query.value(3)}});
  return rows;
}
void HomeModel::refresh() {
  // Explicit refresh also rechecks external launch paths; background model changes
  // only reread affected rows instead of blocking every frame on the whole library.
  m_cacheInvalid = true;
  refreshCached();
}
void HomeModel::refreshCached() {
  QElapsedTimer refreshTimer;
  refreshTimer.start();
  bool readOkay = false;
  const auto saved = stored(&readOkay);
  if (!readOkay) {
    m_error = "Could not read Up next. Your queue has not been changed.";
    emit changed();
    return;
  }
  updateCache();
  m_needsBuild = false;
  ++m_rebuilds;
  // Supersedes a background build still in flight, which started from older rows.
  Shelves shelves = build(m_gameCache, saved);
  shelves.generation = ++m_generation;
  apply(shelves);
  if (qEnvironmentVariableIsSet("OMAKADE_SCROLL_TRACE"))
    qInfo() << "scroll-trace home-refresh-ms" << refreshTimer.elapsed() << "rows" << m_games->rowCount();
}
void HomeModel::backgroundRefresh() {
  QSet<int> patched;
  if (updateCache(&patched)) m_needsBuild = true;
  if (m_inFlight) {
    // The build in flight started before these rows were read; build again once it lands.
    m_needsBuild = true;
    m_rerun = true;
    return;
  }
  if (m_hasShelves && !m_needsBuild) {
    // Nothing moved: carry new artwork, labels and counters into the shelves as they are.
    if (patchShelves(patched)) emit changed();
    return;
  }
  bool readOkay = false;
  const auto saved = stored(&readOkay);
  if (!readOkay) {
    m_error = "Could not read Up next. Your queue has not been changed.";
    emit changed();
    return;
  }
  m_needsBuild = false;
  ++m_rebuilds;
  m_inFlight = true;
  const quint64 generation = ++m_generation;
  // The cache is shared by reference count; the GUI thread detaches it on its next write.
  m_watcher.setFuture(QtConcurrent::run([cache = m_gameCache, saved, generation] {
    Shelves shelves = build(cache, saved);
    shelves.generation = generation;
    return shelves;
  }));
}
bool HomeModel::patchShelves(const QSet<int>& rows) {
  QHash<QString, int> fresh;
  for (int row : rows)
    fresh.insert(m_gameCache.at(row).identity, row);
  if (fresh.isEmpty()) return false;
  bool changedAny = false;
  const auto patch = [&](QVariantList& shelf) {
    for (auto& value : shelf) {
      const auto entry = value.toMap();
      const auto found = fresh.constFind(entry.value("identity").toString());
      if (found == fresh.cend()) continue;
      // Keep what the shelf added to the row: queue keys and suggestion reasons.
      auto merged = displayGame(found.value());
      for (auto it = entry.cbegin(); it != entry.cend(); ++it)
        if (!merged.contains(it.key())) merged.insert(it.key(), it.value());
      if (merged == entry) continue;
      value = merged;
      changedAny = true;
    }
  };
  patch(m_recent);
  patch(m_queue);
  patch(m_suggestions);
  return changedAny;
}
void HomeModel::apply(const Shelves& shelves) {
  const auto materialize = [this](const QVector<ShelfEntry>& entries) {
    QVariantList result;
    result.reserve(entries.size());
    for (const auto& entry : entries) {
      QVariantMap game = entry.row >= 0 ? displayGame(entry.row) : QVariantMap{};
      for (auto detail = entry.details.cbegin(); detail != entry.details.cend(); ++detail)
        game.insert(detail.key(), detail.value());
      result.append(game);
    }
    return result;
  };
  const auto recent = materialize(shelves.recent);
  const auto queue = materialize(shelves.queue);
  const auto suggestions = materialize(shelves.suggestions);
  m_hasShelves = true;
  if (m_recent != recent || m_queue != queue ||
      m_suggestions != suggestions || m_shortcuts != shelves.shortcuts ||
      m_gameCount != shelves.gameCount) {
    m_recent = recent;
    m_queue = queue;
    m_suggestions = suggestions;
    m_shortcuts = shelves.shortcuts;
    m_gameCount = shelves.gameCount;
    emit changed();
  }
}

HomeModel::Shelves HomeModel::build(const QVector<CachedGame>& cache, const QVariantList& saved) {
  Shelves shelves;
  const auto games = identityRows(cache);
  QSet<QString> seen;
  QVector<int> recent;
  for (int row : games) {
    const auto& game = cache.at(row);
    if (!game.available || game.lastPlayed <= 0 || seen.contains(game.identity))
      continue;
    seen.insert(game.identity);
    recent.append(row);
  }
  const auto recentCount = qMin(8, recent.size());
  std::partial_sort(recent.begin(), recent.begin() + recentCount, recent.end(),
                    [&cache](int a, int b) {
    const auto& x = cache.at(a);
    const auto& y = cache.at(b);
    return x.lastPlayed != y.lastPlayed ? x.lastPlayed > y.lastPlayed : x.identity < y.identity;
  });

  QSet<QString> excluded, favoriteGenres;
  for (qsizetype i = 0; i < recentCount; ++i) {
    const int row = recent.at(i);
    const auto& game = cache.at(row);
    shelves.recent.append(ShelfEntry{row, {}});
    excluded.insert(game.identity);
    for (const auto& genre : game.genres)
      favoriteGenres.insert(genre);
  }

  QHash<QString, int> positions;
  for (const auto& value : saved) {
    const auto original = value.toMap();
    const auto key = keyFor(original);
    const int row = games.value(key, -1);
    if (row >= 0 && cache.at(row).hidden)
      continue;
    const auto group = row >= 0 ? cache.at(row).identity : key;
    if (row >= 0)
      excluded.insert(group);
    const auto position = positions.constFind(group);
    if (position != positions.cend()) {
      auto& details = shelves.queue[position.value()].details;
      auto keys = details.value("queueKeys").toStringList();
      keys.append(key);
      details["queueKeys"] = keys;
      continue;
    }
    QVariantMap details;
    if (row < 0) {
      details = original;
      details["available"] = false;
    }
    details["queueKey"] = key;
    details["queueKeys"] = QStringList{key};
    positions.insert(group, shelves.queue.size());
    shelves.queue.append(ShelfEntry{row, std::move(details)});
  }

  // Derive discovery from the whole library, independently of its current filters.
  struct Suggestion {
    int row;
    int priority;
    QString reason;
  };
  QVector<Suggestion> candidates;
  candidates.reserve(cache.size());
  QHash<QString, int> systems, collections, sources;
  seen.clear();
  for (int row : games) {
    const auto& game = cache.at(row);
    if (!game.available || seen.contains(game.identity))
      continue;
    seen.insert(game.identity);
    ++shelves.gameCount;
    if (!game.system.isEmpty()) ++systems[game.system];
    else ++sources[game.source];
    for (const auto& collection : game.collections) ++collections[collection];
    if (excluded.contains(game.identity) || game.status == "completed" || game.status == "abandoned")
      continue;
    int score = 0;
    QString reason;
    if (game.status == "backlog") { score = 300; reason = "From your backlog"; }
    else if (game.favorite) { score = 250; reason = "One of your favorites"; }
    else {
      for (const auto& genre : game.genres) {
        if (favoriteGenres.contains(genre)) {
          score = 200; reason = genre + " · like your recent games"; break;
        }
      }
    }
    if (reason.isEmpty()) {
      if (game.lastPlayed <= 0) { score = 100; reason = "Not played in Omakade yet"; }
      else { score = 50; reason = "Rediscover your library"; }
    }
    candidates.append({row, score, reason});
  }
  const auto suggestionCount = qMin(6, candidates.size());
  std::partial_sort(candidates.begin(), candidates.begin() + suggestionCount, candidates.end(),
                    [&cache](const Suggestion& a, const Suggestion& b) {
    const auto& x = cache.at(a.row);
    const auto& y = cache.at(b.row);
    if (a.priority != b.priority) return a.priority > b.priority;
    if (x.rating != y.rating) return x.rating > y.rating;
    return x.identity < y.identity;
  });
  for (qsizetype i = 0; i < suggestionCount; ++i) {
    const auto& candidate = candidates.at(i);
    shelves.suggestions.append(ShelfEntry{candidate.row, {{"suggestionReason", candidate.reason},
                                                          {"suggestionPriority", candidate.priority}}});
  }
  const auto addShortcuts = [&](const QHash<QString, int>& groups, const QString& kind) {
    auto names = groups.keys();
    std::sort(names.begin(), names.end(), [&](const QString& a, const QString& b) {
      return groups[a] != groups[b] ? groups[a] > groups[b] : a < b;
    });
    for (const auto& name : names) shelves.shortcuts.append(QVariantMap{
      {"kind", kind}, {"value", name}, {"count", groups[name]},
      {"title", kind == "console" ? ConsoleCatalog::displayNameFor(name) : name}});
  };
  addShortcuts(collections, "collection");
  addShortcuts(systems, "console");
  addShortcuts(sources, "source");
  return shelves;
}
bool HomeModel::write(const QVariantList& rows) {
  if (!m_database.transaction()) {
    m_error = "Could not save Up next. Check available storage.";
    emit changed();
    return false;
  }
  QSqlQuery query(m_database);
  bool okay = query.exec("DELETE FROM play_queue");
  for (int i = 0; okay && i < rows.size(); ++i) {
    const auto row = rows[i].toMap();
    query.prepare("INSERT INTO play_queue(source,runner,app_id,title,position) VALUES(?,?,?,?,?)");
    query.addBindValue(row.value("source"));
    query.addBindValue(row.value("runner").toString());
    query.addBindValue(row.value("appId"));
    query.addBindValue(row.value("title"));
    query.addBindValue(i);
    okay = query.exec();
  }
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    m_error = "Could not save Up next. Your queue was kept.";
    emit changed();
    return false;
  }
  const bool hadError = !m_error.isEmpty();
  m_error.clear();
  refreshCached();
  if (hadError)
    emit changed();
  return true;
}
bool HomeModel::enqueue(const QString& source, const QString& runner, const QString& appId) {
  const auto key = keyFor(source, runner, appId);
  QSet<int> patched;
  if (updateCache(&patched) || !patched.isEmpty())
    m_needsBuild = true;
  const auto games = identityRows(m_gameCache);
  const int gameRow = games.value(key, -1);
  if (gameRow < 0 || m_gameCache.at(gameRow).hidden)
    return false;
  const auto& identity = m_gameCache.at(gameRow).identity;
  bool readOkay = false;
  auto rows = stored(&readOkay);
  if (!readOkay) {
    m_error = "Could not read Up next. Your queue has not been changed.";
    emit changed();
    return false;
  }
  for (const auto& row : rows) {
    const auto existing = keyFor(row.toMap());
    const int existingRow = games.value(existing, -1);
    if (existing == key || (existingRow >= 0 && m_gameCache.at(existingRow).identity == identity))
      return true;
  }
  if (rows.size() >= 100) {
    m_error = "Up next holds up to 100 games.";
    emit changed();
    return false;
  }
  rows.append(QVariantMap{{"source", source},
                          {"runner", runner},
                          {"appId", appId},
                          {"title", m_games->index(gameRow).data(GameRoles::Title)}});
  return write(rows);
}
bool HomeModel::remove(const QString& key) {
  refresh();
  QStringList keys;
  for (const auto& item : m_queue)
    if (item.toMap().value("queueKey").toString() == key)
      keys = item.toMap().value("queueKeys").toStringList();
  if (keys.isEmpty())
    return false;
  bool readOkay = false;
  auto rows = stored(&readOkay);
  if (!readOkay) {
    m_error = "Could not read Up next. Your queue has not been changed.";
    emit changed();
    return false;
  }
  for (int i = rows.size() - 1; i >= 0; --i)
    if (keys.contains(keyFor(rows[i].toMap())))
      rows.removeAt(i);
  return write(rows);
}
bool HomeModel::move(const QString& key, int direction) {
  if (direction != -1 && direction != 1)
    return false;
  refresh();
  int index = -1;
  for (int i = 0; i < m_queue.size(); ++i)
    if (m_queue[i].toMap().value("queueKey").toString() == key)
      index = i;
  if (index < 0 || index + direction < 0 || index + direction >= m_queue.size())
    return false;
  auto groups = m_queue;
  groups.swapItemsAt(index, index + direction);
  bool readOkay = false;
  const auto original = stored(&readOkay);
  if (!readOkay) {
    m_error = "Could not read Up next. Your queue has not been changed.";
    emit changed();
    return false;
  }
  QHash<QString, QVariant> byKey;
  for (const auto& row : original)
    byKey.insert(keyFor(row.toMap()), row);
  QVariantList ordered;
  QSet<QString> used;
  for (const auto& group : groups)
    for (const auto& id : group.toMap().value("queueKeys").toStringList()) {
      ordered.append(byKey.value(id));
      used.insert(id);
    }
  // Hidden entries remain saved and keep their relative order.
  for (const auto& row : original)
    if (!used.contains(keyFor(row.toMap())))
      ordered.append(row);
  return write(ordered);
}
