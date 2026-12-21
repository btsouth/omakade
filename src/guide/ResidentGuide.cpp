#include "guide/ResidentGuide.h"
#include "highlights/MediaLibrary.h"
#include "library/PersonalDataRules.h"
#include "tracking/AppNotify.h"
#include "guide/GuideClient.h"
#include "guide/GuideEnvironment.h"
#include "tracking/HyprlandEval.h"
#include "tracking/SessionDatabase.h"
#include "tracking/EpicGames.h"
#include "tracking/SteamInstalls.h"
#include "tracking/ProcFs.h"
#include "tracking/WindowSession.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QUuid>
#include <QtConcurrent>
#include <memory>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <unistd.h>
#include <chrono>

namespace {
QString nonNullText(const QString& value) {
  return value.isNull() ? QStringLiteral("") : value;
}

struct LibraryNoteKey {
  QString source;
  QString runner;
  QString appId;
};

struct LibraryNoteResolveResult {
  enum class Status { Found, NotFound, StorageError };
  Status status = Status::NotFound;
  LibraryNoteKey key;
};

bool tableHasColumn(QSqlDatabase& db, const QString& table, const QString& column) {
  QSqlQuery q(db);
  if (!q.exec(QStringLiteral("PRAGMA table_info(\"%1\")").arg(table))) return false;
  while (q.next()) {
    if (q.value(1).toString() == column) return true;
  }
  return false;
}

// Verifies and resolves the exact (source, runner, appId) key that UnifiedGameModel / GameDetails
// reads from game_notes so Save to Notes never writes an orphan row Game Details cannot show.
LibraryNoteResolveResult resolveLibraryNoteIdentity(QSqlDatabase& db, const QString& rawSource,
                                                    const QString& rawRunner,
                                                    const QString& rawAppId,
                                                    const QString& sessionPath,
                                                    const QString& winePrefix) {
  const QString source = nonNullText(rawSource.trimmed());
  const QString runner = nonNullText(rawRunner.trimmed());
  const QString appId = nonNullText(rawAppId.trimmed());
  const QString path = nonNullText(sessionPath.trimmed());
  const QString prefix = nonNullText(winePrefix.trimmed());
  if (source.isEmpty() || (appId.isEmpty() && path.isEmpty() && prefix.isEmpty())) {
    return {LibraryNoteResolveResult::Status::NotFound, {}};
  }

  QSet<QString> tables;
  {
    QSqlQuery tq(db);
    if (!tq.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type='table'"))) {
      return {LibraryNoteResolveResult::Status::StorageError, {}};
    }
    while (tq.next()) tables.insert(tq.value(0).toString());
  }

  const auto found = [](const QString& s, const QString& r, const QString& a) {
    return LibraryNoteResolveResult{LibraryNoteResolveResult::Status::Found,
                                    {nonNullText(s), nonNullText(r), nonNullText(a)}};
  };
  const auto storageErr = []() {
    return LibraryNoteResolveResult{LibraryNoteResolveResult::Status::StorageError, {}};
  };
  const auto notFound = []() {
    return LibraryNoteResolveResult{LibraryNoteResolveResult::Status::NotFound, {}};
  };

  if (source == QLatin1String("Steam")) {
    if (!tables.contains(QStringLiteral("games"))) return notFound();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT 1 FROM games WHERE app_id = ? LIMIT 1"));
    q.addBindValue(appId);
    if (!q.exec()) return storageErr();
    return q.next() ? found(source, QStringLiteral(""), appId) : notFound();
  }
  if (source == QLatin1String("Heroic") || source == QLatin1String("GOG")) {
    if (!tables.contains(QStringLiteral("heroic_games"))) return notFound();
    QSqlQuery q(db);
    if (!runner.isEmpty() && !appId.isEmpty()) {
      q.prepare(QStringLiteral(
          "SELECT runner, app_id FROM heroic_games WHERE runner = ? AND app_id = ? LIMIT 1"));
      q.addBindValue(runner);
      q.addBindValue(appId);
      if (!q.exec()) return storageErr();
      if (q.next()) {
        const QString r = nonNullText(q.value(0).toString());
        return found(r == QLatin1String("gog-direct") ? QStringLiteral("GOG")
                                                      : QStringLiteral("Heroic"),
                     r, q.value(1).toString());
      }
    }
    const QString lookupPath = !path.isEmpty() ? path : appId;
    const bool hasPrefix = tableHasColumn(db, QStringLiteral("heroic_games"), QStringLiteral("wine_prefix"));
    if (!lookupPath.isEmpty() || (hasPrefix && !prefix.isEmpty())) {
      QStringList clauses;
      QVariantList binds;
      if (!lookupPath.isEmpty()) {
        clauses << QStringLiteral("directory = ?");
        binds << lookupPath;
        if (hasPrefix) {
          clauses << QStringLiteral("wine_prefix = ?");
          binds << lookupPath;
        }
      }
      if (hasPrefix && !prefix.isEmpty()) {
        clauses << QStringLiteral("wine_prefix = ?");
        binds << prefix;
      }
      q.prepare(QStringLiteral("SELECT runner, app_id FROM heroic_games WHERE (%1) AND observed_at > 0 LIMIT 2")
                    .arg(clauses.join(QStringLiteral(" OR "))));
      for (const QVariant& b : binds) q.addBindValue(b);
      if (!q.exec()) return storageErr();
      if (q.next()) {
        const QString r = nonNullText(q.value(0).toString());
        const QString a = nonNullText(q.value(1).toString());
        if (!q.next()) {
          return found(r == QLatin1String("gog-direct") ? QStringLiteral("GOG")
                                                        : QStringLiteral("Heroic"),
                       r, a);
        }
      }
    }
    return notFound();
  }
  if (source == QLatin1String("Lutris")) {
    if (!tables.contains(QStringLiteral("lutris_games"))) return notFound();
    const bool hasPrefix = tableHasColumn(db, QStringLiteral("lutris_games"), QStringLiteral("wine_prefix"));
    const QString lookupPath = !path.isEmpty() ? path : appId;
    QStringList clauses{QStringLiteral("id = ?"), QStringLiteral("directory = ?")};
    QVariantList binds{appId, lookupPath};
    if (hasPrefix) {
      clauses << QStringLiteral("wine_prefix = ?");
      binds << (!prefix.isEmpty() ? prefix : lookupPath);
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT id FROM lutris_games WHERE (%1) AND observed_at > 0 LIMIT 2")
                  .arg(clauses.join(QStringLiteral(" OR "))));
    for (const QVariant& b : binds) q.addBindValue(b);
    if (!q.exec()) return storageErr();
    if (q.next()) {
      const QString id = nonNullText(q.value(0).toString());
      if (!q.next()) return found(source, QStringLiteral(""), id);
    }
    return notFound();
  }
  if (source == QLatin1String("Battle.net")) {
    if (!tables.contains(QStringLiteral("battlenet_games"))) return notFound();
    const QString lookupPath = !path.isEmpty() ? path : appId;
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT COALESCE(runner, ''), game_id FROM battlenet_games "
        "WHERE (game_id = ? OR install_path = ? OR wine_prefix = ?) AND observed_at > 0 LIMIT 2"));
    q.addBindValue(appId);
    q.addBindValue(lookupPath);
    q.addBindValue(!prefix.isEmpty() ? prefix : lookupPath);
    if (!q.exec()) return storageErr();
    if (q.next()) {
      const QString r = nonNullText(q.value(0).toString());
      const QString id = nonNullText(q.value(1).toString());
      if (!q.next()) return found(source, r, id);
    }
    return notFound();
  }
  if (source == QLatin1String("Faugus")) {
    if (!tables.contains(QStringLiteral("faugus_games"))) return notFound();
    const bool hasPrefix = tableHasColumn(db, QStringLiteral("faugus_games"), QStringLiteral("wine_prefix"));
    const QString lookupPath = !path.isEmpty() ? path : appId;
    QStringList clauses{QStringLiteral("game_id = ?"), QStringLiteral("executable_path = ?")};
    QVariantList binds{appId, lookupPath};
    if (hasPrefix) {
      clauses << QStringLiteral("wine_prefix = ?");
      binds << (!prefix.isEmpty() ? prefix : lookupPath);
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT game_id FROM faugus_games WHERE (%1) AND observed_at > 0 LIMIT 2")
                  .arg(clauses.join(QStringLiteral(" OR "))));
    for (const QVariant& b : binds) q.addBindValue(b);
    if (!q.exec()) return storageErr();
    if (q.next()) {
      const QString id = nonNullText(q.value(0).toString());
      if (!q.next()) return found(source, QStringLiteral(""), id);
    }
    return notFound();
  }
  if (source == QLatin1String("PCSX2")) {
    if (!tables.contains(QStringLiteral("pcsx2_games"))) return notFound();
    const QString discPath =
        appId.startsWith(QStringLiteral("path:")) ? appId.mid(5) : (path.isEmpty() ? appId : path);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT COALESCE(serial, ''), path FROM pcsx2_games "
        "WHERE (path = ? OR game_id = ?) AND observed_at > 0 LIMIT 2"));
    q.addBindValue(discPath);
    q.addBindValue(appId);
    if (!q.exec()) return storageErr();
    if (q.next()) {
      const QString serial = nonNullText(q.value(0).toString());
      const QString p = nonNullText(q.value(1).toString());
      if (!q.next() && !p.isEmpty()) {
        return found(source, serial, QStringLiteral("path:%1").arg(p));
      }
    }
    return notFound();
  }
  if (source == QLatin1String("RPCS3")) {
    if (!tables.contains(QStringLiteral("rpcs3_games"))) return notFound();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT COALESCE(title_id, ''), game_id FROM rpcs3_games "
        "WHERE (title_id = ? OR game_id = ? OR path = ?) AND observed_at > 0 LIMIT 2"));
    q.addBindValue(appId);
    q.addBindValue(appId);
    q.addBindValue(path.isEmpty() ? appId : path);
    if (!q.exec()) return storageErr();
    if (q.next()) {
      const QString tid = nonNullText(q.value(0).toString());
      const QString gid = nonNullText(q.value(1).toString());
      if (!q.next()) return found(source, QStringLiteral(""), tid.isEmpty() ? gid : tid);
    }
    return notFound();
  }
  if (source == QLatin1String("Manual")) {
    if (!tables.contains(QStringLiteral("manual_games"))) return notFound();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT 1 FROM manual_games WHERE id = ? AND active = 1 LIMIT 1"));
    q.addBindValue(appId);
    if (!q.exec()) return storageErr();
    return q.next() ? found(source, QStringLiteral(""), appId) : notFound();
  }

  static const QHash<QString, QPair<QString, bool>> kTableForSource{
      {QStringLiteral("RetroArch"), {QStringLiteral("retroarch_games"), false}},
      {QStringLiteral("Xodus Nexus"), {QStringLiteral("xodus_games"), false}},
      {QStringLiteral("Dolphin"), {QStringLiteral("dolphin_games"), true}},
      {QStringLiteral("Ryujinx"), {QStringLiteral("ryujinx_games"), true}},
      {QStringLiteral("shadPS4"), {QStringLiteral("shadps4_games"), true}},
      {QStringLiteral("melonDS"), {QStringLiteral("melonds_games"), true}},
      {QStringLiteral("PPSSPP"), {QStringLiteral("ppsspp_games"), false}},
      {QStringLiteral("Cemu"), {QStringLiteral("cemu_games"), false}},
      {QStringLiteral("Xenia"), {QStringLiteral("xenia_games"), false}},
      {QStringLiteral("Lichii"), {QStringLiteral("lichii_games"), false}},
      {QStringLiteral("Epic Games"), {QStringLiteral("epic_games"), false}},
      {QStringLiteral("Minecraft"), {QStringLiteral("minecraft_games"), false}},
      {QStringLiteral("GeForce NOW"), {QStringLiteral("geforcenow_games"), false}},
      {QStringLiteral("Xbox Cloud Gaming"), {QStringLiteral("xboxcloud_games"), false}},
      {QStringLiteral("Bottles"), {QStringLiteral("bottles_games"), false}},
      {QStringLiteral("Itch.io"), {QStringLiteral("itch_games"), false}},
      {QStringLiteral("ScummVM"), {QStringLiteral("scummvm_games"), false}},
      {QStringLiteral("Game Vibes"), {QStringLiteral("game_vibes_games"), false}},
      {QStringLiteral("Ports"), {QStringLiteral("native_port_games"), false}},
      {QStringLiteral("Kyty"), {QStringLiteral("kyty_games"), false}},
  };
  const auto it = kTableForSource.constFind(source);
  if (it == kTableForSource.constEnd() || !tables.contains(it.value().first)) return notFound();
  const QString table = it.value().first;
  const bool hasFlatpakRunner = it.value().second;
  QSqlQuery q(db);
  if (hasFlatpakRunner) {
    q.prepare(QStringLiteral(
                  "SELECT COALESCE(flatpak_app_id, ''), game_id FROM \"%1\" WHERE game_id = ? LIMIT 1")
                  .arg(table));
    q.addBindValue(appId);
    if (!q.exec()) return storageErr();
    if (q.next()) return found(source, q.value(0).toString(), q.value(1).toString());
  } else {
    q.prepare(QStringLiteral("SELECT game_id FROM \"%1\" WHERE game_id = ? LIMIT 1").arg(table));
    q.addBindValue(appId);
    if (!q.exec()) return storageErr();
    if (q.next()) return found(source, QStringLiteral(""), q.value(0).toString());
  }
  return notFound();
}

bool homeButtonOpensGuide() {
  const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                       QStringLiteral("/omakade/config.toml");
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return true;
  static const QRegularExpression off(QStringLiteral("(?m)^home_button_opens_guide\\s*=\\s*false\\s*$"));
  return !off.match(QString::fromUtf8(file.readAll())).hasMatch();
}

QString configuredSteamId() {
  const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                       QStringLiteral("/omakade/config.toml");
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
  static const QRegularExpression steamIdPattern(
      QStringLiteral("(?m)^steam_id\\s*=\\s*\"(7656119[0-9]{10})\"\\s*$"));
  const QRegularExpressionMatch match = steamIdPattern.match(QString::fromUtf8(file.readAll()));
  return match.hasMatch() ? match.captured(1) : QString{};
}

// Fast stat-only parent PID table for process-tree ancestry checks without reading cmdline/exe/environ.
QHash<qint64, qint64> readParentPids() {
  QHash<qint64, qint64> parents;
  QDir procDir(QStringLiteral("/proc"));
  for (const QString& entry : procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    bool ok = false;
    const qint64 pid = entry.toLongLong(&ok);
    if (!ok || pid <= 0) continue;
    QFile stat(QStringLiteral("/proc/%1/stat").arg(entry));
    if (!stat.open(QIODevice::ReadOnly)) continue;
    const QByteArray raw = stat.read(512);
    const qsizetype closeParen = raw.lastIndexOf(')');
    if (closeParen < 0 || closeParen + 2 >= raw.size()) continue;
    // After ") ": state ppid ...
    const QList<QByteArray> fields = raw.mid(closeParen + 2).split(' ');
    if (fields.size() >= 2) {
      bool ppidOk = false;
      const qint64 ppid = fields.at(1).toLongLong(&ppidOk);
      if (ppidOk && ppid > 0) parents.insert(pid, ppid);
    }
  }
  return parents;
}

QJsonArray sessionIdentities(const QJsonArray& sessions) {
  QJsonArray result;
  for (const auto& value : sessions) { auto session = value.toObject(); session.remove("elapsedSeconds"); result.append(session); }
  return result;
}
struct Snapshot { QVariantMap session, metadata; QString output; GameModeWindow window; bool locked = false, focused = false; };
// Read only the focused process, never the whole environment or a whole-process Steam scan.
QVariantMap focusedSteam(qint64 pid) {
  static QHash<QString, QVariantMap> cache;
  if (pid <= 1 || !ProcFs::processRunning(pid)) return {};
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  if (!stat.open(QIODevice::ReadOnly)) return {};
  const auto raw = stat.readAll(); const auto fields = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ');
  if (fields.size() < 20) return {};
  const auto start = fields[19].toLongLong();
  const auto key = QString::number(pid) + ":" + QString::number(start);
  if (cache.contains(key)) return cache.value(key);
  if (cache.size() >= 64) cache.clear();
  cache.insert(key, {});
  QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
  if (!comm.open(QIODevice::ReadOnly)) return {};
  const auto name = comm.readAll().trimmed(); if (name == "steam" || name == "steamwebhelper") return {};
  QFile environment(QStringLiteral("/proc/%1/environ").arg(pid));
  if (!environment.open(QIODevice::ReadOnly)) return {};
  QString id;
  for (const auto& field : environment.read(1024 * 1024).split('\0'))
    if (field.startsWith("SteamAppId=")) id = QString::fromLatin1(field.mid(11));
  if (GuideArt::appId("Steam", {{"appId", id}}).isEmpty() || !ProcFs::processAlive(pid, start)) return {};
  const QVariantMap result{{"pid", pid}, {"procStart", start}, {"source", "Steam"}, {"path", id}};
  cache.insert(key, result); return result;
}
QJsonArray liveSessionKey(const QVector<LiveSessions::Entry>& entries) {
  QJsonArray result;
  for (const auto& entry : entries) {
    result.append(QJsonObject{
        {"pid", entry.pid}, {"procStart", entry.procStart}, {"path", entry.gamePath},
        {"source", entry.source}, {"name", entry.name}, {"winePrefix", entry.winePrefix},
        {"paused", entry.paused}, {"fromWindowTitle", entry.fromWindowTitle}});
  }
  return result;
}
Snapshot snapshot(const QJsonObject& active, const QJsonArray& clients, const QJsonArray& monitors,
                  const QJsonArray& published, const QVector<LiveSessions::Entry>& liveEntries = {}) {
  static QMutex mutex; QMutexLocker lock(&mutex);
  static QByteArray previousKey;
  static Snapshot previous;
  const auto databasePath = SessionDatabase::defaultDatabasePath();
  const QFileInfo databaseFile(databasePath), wal(databasePath + "-wal");
  const auto key = QJsonDocument(QJsonObject{{"active", active}, {"clients", clients}, {"monitors", monitors},
    {"published", published}, {"live", liveSessionKey(liveEntries)}, {"steamId", configuredSteamId()},
    {"dbTime", QString::number(databaseFile.lastModified().toMSecsSinceEpoch())}, {"dbSize", QString::number(databaseFile.size())},
    {"walTime", QString::number(wal.lastModified().toMSecsSinceEpoch())}, {"walSize", QString::number(wal.size())}}).toJson(QJsonDocument::Compact);
  bool locked = false;
  // Lock ownership is checked even when the session/database cache is unchanged.
  for (const auto& pid : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (QFileInfo("/proc/" + pid).ownerId() != uint(::getuid())) continue;
    QFile comm("/proc/" + pid + "/comm");
    if (comm.open(QIODevice::ReadOnly) && QList<QByteArray>{"hyprlock", "swaylock", "gtklock", "waylock"}.contains(comm.readAll().trimmed())) { locked = true; break; }
  }
  // A window session lives as long as its window, and the clients are part of the key.
  if (key == previousKey && (previous.session.isEmpty() || WindowSession::isWindowSession(previous.session) ||
                             ProcFs::processAlive(previous.session.value("pid").toLongLong(), previous.session.value("procStart").toLongLong()))) {
    previous.locked = locked;
    if (!previous.session.isEmpty() && !WindowSession::isWindowSession(previous.session)) {
      const qint64 pid = previous.session.value("pid").toLongLong();
      const qint64 launcherPid = previous.session.value("launcherPid").toLongLong();
      const QString source = previous.session.value("source").toString();
      const QString path = previous.session.value("path").toString();
      for (const auto& entry : liveEntries) {
        if ((entry.pid == pid || (launcherPid > 0 && entry.pid == launcherPid)) &&
            entry.source == source && entry.gamePath == path) {
          previous.session.insert("elapsedSeconds", entry.elapsedSeconds);
          break;
        }
      }
    }
    return previous;
  }
  Snapshot result; result.locked = locked;
  // Games followed by their window carry no pid and are matched by their window alone: the
  // window may be the user's own browser, so no pid rule may ever pick one.
  QVariantList candidates;
  for (const auto& value : published)
    if (!WindowSession::isWindowSession(value.toObject())) candidates.append(value.toObject().toVariantMap());
  const auto windowOf = [&clients](const QVariantMap& session) {
    const auto address = session.value("address").toString();
    const auto client = WindowSession::find(clients, session.value("source").toString(), address);
    return client.value("address").toString() == address ? client : QJsonObject{};
  };
  // The focused window first, before any process.
  result.session = ResidentGuide::windowSession(published, clients, active, true);
  QSet<QString> seenLive;
  const auto candidateKey = [](qint64 pid, qint64 procStart, const QString& source, const QString& path) {
    return QStringLiteral("%1|%2|%3|%4").arg(pid).arg(procStart).arg(source, path);
  };
  // Authoritative in-process live sessions from sessiond's poller work even when playtime
  // history recording is off or the database is temporarily unavailable.
  for (const auto& entry : liveEntries) {
    qint64 resolvedStart = entry.procStart;
    if (entry.fromWindowTitle || resolvedStart <= 0) {
      if (!ProcFs::processRunning(entry.pid)) continue;
      // Resolve live procStart for guide liveness tracking while marking fromWindowTitle so
      // Stop stays refused for unverified title-matched identities.
      if (QFileInfo(QStringLiteral("/proc/%1").arg(entry.pid)).ownerId() != static_cast<uint>(::geteuid())) {
        continue;
      }
      QFile statFile(QStringLiteral("/proc/%1/stat").arg(entry.pid));
      if (!statFile.open(QIODevice::ReadOnly)) continue;
      const QByteArray raw = statFile.read(4096);
      const qsizetype closeParen = raw.lastIndexOf(')');
      const QList<QByteArray> fields =
          closeParen >= 0 && closeParen + 2 < raw.size()
              ? raw.mid(closeParen + 2).simplified().split(' ')
              : QList<QByteArray>{};
      bool ok = false;
      resolvedStart = fields.size() >= 20 ? fields.at(19).toLongLong(&ok) : -1;
      if (!ok || resolvedStart < 0 || !ProcFs::processAlive(entry.pid, resolvedStart)) continue;
    } else if (!ProcFs::processAlive(entry.pid, resolvedStart)) {
      continue;
    }
    const QString k = candidateKey(entry.pid, resolvedStart, entry.source, entry.gamePath);
    if (seenLive.contains(k)) continue;
    seenLive.insert(k);
    QVariantMap candidate{{"pid", entry.pid}, {"procStart", resolvedStart}, {"path", entry.gamePath},
                          {"source", entry.source}, {"name", entry.name},
                          {"elapsedSeconds", entry.elapsedSeconds},
                          {"fromWindowTitle", entry.fromWindowTitle || entry.procStart <= 0}};
    if (!entry.winePrefix.isEmpty()) candidate.insert("winePrefix", entry.winePrefix);
    candidates.append(candidate);
  }
  const auto connection = "omakade-guide-snapshot-" + QUuid::createUuid().toString();
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
    database.setDatabaseName(SessionDatabase::defaultDatabasePath());
    database.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=30");
    if (database.open()) {
      // An Epic session records the game's first program, which may own no window; its prefix
      // finds the program that does.
      const auto epicGames = EpicGames::read(database).value_or(QHash<QString, QString>{});
      for (const auto& row : SessionDatabase::openSessions(database)) {
        if (!ProcFs::processAlive(row.pid, row.procStart)) continue;
        const QString k = candidateKey(row.pid, row.procStart, row.source, row.gamePath);
        if (seenLive.contains(k)) continue;
        seenLive.insert(k);
        QVariantMap candidate{{"pid", row.pid}, {"procStart", row.procStart}, {"path", row.gamePath},
          {"source", row.source}, {"name", SteamInstalls::sessionTitle(database, row.source, row.gamePath)},
          {"elapsedSeconds", row.seconds + qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - (row.heartbeatAt > 0 ? row.heartbeatAt : row.startedAt))}};
        if (row.source == EpicGames::kSource)
          if (const QString app = epicGames.key(row.gamePath); !app.isEmpty())
            candidate.insert("winePrefix", EpicGames::winePrefix(EpicGames::dataRoot(), app));
        candidates.append(candidate);
      }
      const auto focused = active.value("pid").toInteger();
      if (result.session.isEmpty() && !candidates.isEmpty()) {
        const QHash<qint64, qint64> parents = readParentPids();
        result.session = ResidentGuide::processSession(candidates, clients, focused,
                                                       &ResidentGuide::readWindowProcess,
                                                       &ProcFs::processAlive, &ResidentGuide::isLauncherPid,
                                                       parents);
      }
      if (result.session.isEmpty() && active.value("fullscreen").toInt() != 0) result.session = focusedSteam(focused);
      auto loadCatalogDetails = [&database, &result](const QString& source, const QString& appId,
                                                     const QString& runner = {},
                                                     const QString& recordPath = {}) {
        if (source.isEmpty() || appId.isEmpty()) return;
        QSqlQuery tags(database);
        tags.prepare("SELECT tags_json FROM game_organization WHERE source = ? AND app_id = ?");
        tags.addBindValue(source);
        tags.addBindValue(appId);
        QStringList values;
        if (tags.exec()) while (tags.next())
          for (const auto& value : QJsonDocument::fromJson(tags.value(0).toByteArray()).array())
            values.append(value.toString());
        if (!values.isEmpty() || !result.metadata.contains("tags"))
          result.metadata.insert("tags", values);

        auto loadMetaForKey = [&](const QString& key) {
          QSqlQuery meta(database);
          meta.prepare("SELECT payload FROM game_metadata WHERE game_key = ?");
          meta.addBindValue(key);
          if (!meta.exec() || !meta.next()) return false;
          const auto obj = QJsonDocument::fromJson(meta.value(0).toByteArray()).object();
          QStringList modes, genres;
          for (const auto& v : obj.value("gameModes").toArray())
            if (!v.toString().isEmpty()) modes.append(v.toString());
          for (const auto& v : obj.value("genres").toArray())
            if (!v.toString().isEmpty()) genres.append(v.toString());
          if (!modes.isEmpty()) result.metadata.insert("gameModes", modes);
          if (!genres.isEmpty()) result.metadata.insert("genres", genres);
          if (const QString summary = obj.value("summary").toString(); !summary.isEmpty())
            result.metadata.insert("summary", summary);
          return true;
        };
        if (runner.isEmpty() || !loadMetaForKey(source + QChar(0) + runner + QChar(0) + appId))
          loadMetaForKey(source + QChar(0) + QChar(0) + appId);

        // Load unlocked achievements strictly scoped to sources that populate the achievements
        // table (never cross-match unscoped IDs from other launchers, and never load locked
        // achievements or personal notes for Ask).
        QString achKey;
        if (source == QStringLiteral("Steam") || source == QStringLiteral("RetroArch")) {
          achKey = appId;
        } else if (source == QStringLiteral("Xodus Nexus")) {
          static const QRegularExpression validXodusId(QStringLiteral("^[a-f0-9]{16}$"));
          if (validXodusId.match(appId).hasMatch()) achKey = QStringLiteral("xodus:") + appId;
        }
        if (!achKey.isEmpty()) {
          QSqlQuery sum(database);
          sum.prepare("SELECT unlocked, total FROM achievement_summary WHERE app_id = ? LIMIT 1");
          sum.addBindValue(achKey);
          if (sum.exec() && sum.next() && sum.value(1).toInt() > 0) {
            result.metadata.insert("achievementsUnlocked", sum.value(0).toInt());
            result.metadata.insert("achievementsTotal", sum.value(1).toInt());
          }
          QSqlQuery achs(database);
          achs.prepare("SELECT title, description FROM achievements "
                       "WHERE app_id = ? AND unlocked = 1 ORDER BY unlock_time DESC LIMIT 10");
          achs.addBindValue(achKey);
          QStringList recent;
          if (achs.exec()) {
            while (achs.next()) {
              const QString t = achs.value(0).toString().simplified();
              const QString d = achs.value(1).toString().simplified();
              if (t.isEmpty()) continue;
              recent.append(d.isEmpty() ? t : QStringLiteral("%1 (%2)").arg(t, d));
            }
          }
          if (!recent.isEmpty()) result.metadata.insert("recentUnlockedAchievements", recent);
        }
        const QString sessionKey = recordPath.isEmpty() ? result.session.value("path").toString() : recordPath;
        if (!sessionKey.isEmpty()) {
          QSqlQuery pt(database);
          pt.prepare("SELECT COALESCE(SUM(seconds), 0) FROM play_sessions WHERE game_path = ?");
          pt.addBindValue(sessionKey);
          if (pt.exec() && pt.next() && pt.value(0).toLongLong() > 0)
            result.metadata.insert("recordedPlaytimeSeconds", pt.value(0).toLongLong());
        }
      };
      if (result.session.value("source") == "Steam") {
        const auto rawKey = result.session.value("path").toString();
        QString resolvedAppId = rawKey;
        auto lookupSteam = [&](const QString& candidateAppId) -> bool {
          if (candidateAppId.isEmpty()) return false;
          QSqlQuery query(database);
          query.prepare(
              "SELECT games.app_id, games.title, installations.library_path, installations.install_dir, "
              "installations.cover_path, installations.hero_path, installations.logo_path, "
              "installations.playtime_minutes "
              "FROM games JOIN installations USING(app_id) WHERE games.app_id = ? LIMIT 1");
          query.addBindValue(candidateAppId);
          if (!query.exec() || !query.next()) return false;
          const QString appId = query.value(0).toString();
          const QString libraryPath = query.value(2).toString();
          const QString installDir = query.value(3).toString();
          const QString installPath =
              (!libraryPath.isEmpty() && !installDir.isEmpty())
                  ? SteamInstalls::installPath(libraryPath, installDir)
                  : QString{};
          qint64 steamMinutes = query.value(7).toLongLong();
          const QString steamId = configuredSteamId();
          if (!steamId.isEmpty()) {
            QSqlQuery ownedQuery(database);
            ownedQuery.prepare("SELECT MAX(playtime_minutes) FROM owned_games WHERE app_id = ? AND steam_id = ?");
            ownedQuery.addBindValue(appId);
            ownedQuery.addBindValue(steamId);
            if (ownedQuery.exec() && ownedQuery.next()) {
              steamMinutes = qMax(steamMinutes, ownedQuery.value(0).toLongLong());
            }
          }
          result.metadata = {{"title", query.value(1)}, {"appId", appId}, {"coverPath", query.value(4)},
                             {"heroPath", query.value(5)}, {"logoPath", query.value(6)}};
          if (steamMinutes > 0) result.metadata.insert("playtimeSeconds", steamMinutes * 60);
          result.session.insert("name", query.value(1));
          result.session.insert("appId", appId);
          loadCatalogDetails(QStringLiteral("Steam"), appId, {}, installPath.isEmpty() ? rawKey : installPath);
          return true;
        };
        bool foundSteam = lookupSteam(resolvedAppId);
        if (!foundSteam) {
          if (const auto installs = SteamInstalls::read(database); installs.has_value()) {
            const QString byPath = installs->key(rawKey);
            if (!byPath.isEmpty()) foundSteam = lookupSteam(byPath);
          }
        }
        if (!foundSteam) {
          result.session.clear(); // Exact library installation required, as before.
        }
      } else if (!result.session.isEmpty()) {
        const QString source = result.session.value("source").toString();
        QString id = result.session.value("appId", result.session.value("path")).toString();
        QString runner = result.session.value("runner").toString();
        if (source == QLatin1String("Xodus Nexus") && !id.isEmpty()) {
          QSqlQuery xq(database);
          xq.prepare("SELECT game_id, anti_cheat FROM xodus_games WHERE game_id = ? OR install_path = ? LIMIT 1");
          xq.addBindValue(id);
          xq.addBindValue(result.session.value("path").toString());
          if (xq.exec() && xq.next()) {
            if (const QString resolvedId = xq.value(0).toString(); !resolvedId.isEmpty()) {
              id = resolvedId;
              result.metadata.insert("appId", resolvedId);
            }
            if (xq.value(1).toInt() != 0) result.metadata.insert("online", true);
          }
        } else if (source == QLatin1String("RetroArch") && !id.isEmpty()) {
          QSqlQuery rq(database);
          rq.prepare("SELECT game_id, name, system, playtime_seconds FROM retroarch_games "
                     "WHERE game_id = ? OR content_path = ? LIMIT 1");
          rq.addBindValue(id);
          rq.addBindValue(result.session.value("path").toString());
          if (rq.exec() && rq.next()) {
            if (const QString resolvedId = rq.value(0).toString(); !resolvedId.isEmpty()) {
              id = resolvedId;
              result.metadata.insert("appId", resolvedId);
              result.session.insert("appId", resolvedId);
            }
            if (const QString title = rq.value(1).toString(); !title.isEmpty()) {
              result.metadata.insert("title", title);
              result.session.insert("name", title);
            }
            if (const QString sys = rq.value(2).toString(); !sys.isEmpty()) {
              result.metadata.insert("system", sys);
            }
            if (const qint64 secs = rq.value(3).toLongLong(); secs > 0) {
              result.metadata.insert("playtimeSeconds", secs);
            }
          }
        } else if (source == QLatin1String("Heroic") && !id.isEmpty()) {
          // When Heroic hands off a launch to an already-running instance and the stub exits,
          // the recorder matches by install directory without app_id or runner. Resolve the
          // unique active installed heroic_games record (ignoring retired, uninstalled, and
          // gog-direct entries) so notes and metadata keep exact identity.
          bool hasInstalled = false;
          QSqlQuery pragma(database);
          if (pragma.exec(QStringLiteral("PRAGMA table_info(heroic_games)"))) {
            while (pragma.next()) {
              if (pragma.value(1).toString() == QLatin1String("installed")) {
                hasInstalled = true;
                break;
              }
            }
          }
          QSqlQuery hq(database);
          hq.prepare(QStringLiteral(
                         "SELECT app_id, runner, name FROM heroic_games "
                         "WHERE observed_at > 0 %1 AND runner <> 'gog-direct' "
                         "AND ((app_id = ? AND (? = '' OR runner = ?)) OR directory = ?) LIMIT 2")
                         .arg(hasInstalled ? QStringLiteral("AND installed = 1") : QString{}));
          hq.addBindValue(id);
          hq.addBindValue(runner);
          hq.addBindValue(runner);
          hq.addBindValue(result.session.value("path").toString());
          if (hq.exec() && hq.next()) {
            const QString resolvedId = hq.value(0).toString();
            const QString resolvedRunner = hq.value(1).toString();
            const QString resolvedName = hq.value(2).toString();
            if (!hq.next()) {
              if (!resolvedId.isEmpty()) {
                id = resolvedId;
                result.metadata.insert("appId", resolvedId);
                result.session.insert("appId", resolvedId);
              }
              if (!resolvedRunner.isEmpty()) {
                runner = resolvedRunner;
                result.metadata.insert("runner", resolvedRunner);
                result.session.insert("runner", resolvedRunner);
              }
              if (!resolvedName.isEmpty()) {
                result.metadata.insert("title", resolvedName);
                result.session.insert("name", resolvedName);
              }
            }
          }
        }
        if (!runner.isEmpty()) result.metadata.insert("runner", runner);
        loadCatalogDetails(source, id, runner, result.session.value("path").toString());
      }
    } else if (result.session.isEmpty() && !candidates.isEmpty()) {
      // Live sessions remain usable even when the library database cannot be opened.
      const auto focused = active.value("pid").toInteger();
      const QHash<qint64, qint64> parents = readParentPids();
      result.session = ResidentGuide::processSession(candidates, clients, focused,
                                                     &ResidentGuide::readWindowProcess,
                                                     &ProcFs::processAlive, &ResidentGuide::isLauncherPid,
                                                     parents);
    }
  }
  QSqlDatabase::removeDatabase(connection);
  // GUI launch tracking works even when recording or the database is unavailable.
  if (result.session.isEmpty()) for (const auto& candidate : published) {
    const auto session = candidate.toObject().toVariantMap();
    if (WindowSession::isWindowSession(session)) continue;
    if (!ProcFs::processAlive(session.value("pid").toLongLong(), session.value("procStart").toLongLong())) continue;
    // A launcher's window is never its game's; the prefix step below finds the game.
    if (ResidentGuide::isLauncherPid(session.value("pid").toLongLong())) continue;
    for (const auto& value : clients) if (value.toObject().value("pid").toInteger() == session.value("pid").toLongLong()) { result.session = session; break; }
    if (!result.session.isEmpty()) break;
  }
  // A launcher whose game runs in a prefix of its own, outside the launched process.
  if (result.session.isEmpty()) {
    QJsonArray launchers;
    for (const auto& candidate : published) {
      const auto session = candidate.toObject();
      if (!WindowSession::isWindowSession(session) && !session.value("winePrefix").toString().isEmpty() &&
          ProcFs::processAlive(session.value("pid").toInteger(), session.value("procStart").toInteger()))
        launchers.append(session);
    }
    if (!launchers.isEmpty())
      result.session = ResidentGuide::prefixSession(launchers, clients, active.value("pid").toInteger(),
                                                    &ResidentGuide::readWindowProcess);
  }
  // A game window behind another window remains a guide target while it is open.
  if (result.session.isEmpty()) result.session = ResidentGuide::windowSession(published, clients, active, false);
  const bool windowSession = WindowSession::isWindowSession(result.session);
  // A game the recorder found by its process still gets the library's title and art when the
  // library launched that same process; otherwise a PS4 game reads as its title ID.
  if (!result.session.isEmpty() && !windowSession && !result.session.contains("metadata")) for (const auto& candidate : published) {
    const auto session = candidate.toObject().toVariantMap();
    if (WindowSession::isWindowSession(session)) continue;
    if (session.value("pid").toLongLong() != result.session.value("pid").toLongLong() ||
        session.value("procStart").toLongLong() != result.session.value("procStart").toLongLong()) continue;
    result.session.insert("metadata", session.value("metadata"));
    break;
  }
  const auto publishedMetadata = result.session.value("metadata").toMap();
  for (auto it = publishedMetadata.cbegin(); it != publishedMetadata.cend(); ++it) result.metadata.insert(it.key(), it.value());
  // A game inside a wrapper such as Gamescope shows in the wrapper's window.
  const qint64 windowPid = result.session.value("windowPid", result.session.value("pid")).toLongLong();
  result.focused = !result.session.isEmpty() &&
                   (windowSession ? active.value("address").toString() == result.session.value("address").toString()
                                  : windowPid == active.value("pid").toInteger());
  if (!result.session.isEmpty() && !result.session.contains("path"))
    result.session.insert("path", result.session.value("source") == "Steam" ? result.session.value("appId") : result.session.value("installPath"));
  for (const auto& value : clients) {
    const auto client = value.toObject();
    if (windowSession ? client != windowOf(result.session)
                      : client.value("pid").toInteger() != windowPid) continue;
    result.window.address = client.value("address").toString();
    if (!result.session.isEmpty() && client.value("pid").toInteger() > 0)
      result.session.insert("windowPid", client.value("pid").toInteger());
    const int monitor = client.value("monitor").toInt(-1);
    for (const auto& value : monitors) if (value.toObject().value("id").toInt(-2) == monitor) result.output = value.toObject().value("name").toString();
    result.window.output = result.output;
    if (!result.session.isEmpty() && result.session.value("name").toString().isEmpty()) {
      result.session.insert("name", client.value("title").toString());
      result.session.insert("nameFromWindowTitle", true);
    }
    break;
  }
  if (!result.session.isEmpty() && !windowSession) {
    static QHash<QString, QVariantMap> performanceSources;
    const auto identity = QString::number(result.session.value("pid").toLongLong()) + ":" + QString::number(result.session.value("procStart").toLongLong());
    if (!performanceSources.contains(identity)) {
      if (performanceSources.size() >= 64) performanceSources.clear();
      performanceSources.insert(identity, GuideActions::performanceSource(result.session.value("pid").toLongLong(), result.session.value("procStart").toLongLong()));
    }
    result.session.insert("performanceSource", performanceSources.value(identity));
  }
  previousKey = key; previous = result; return result;
}
bool calmDesktop(const QProcessEnvironment& environment, const QJsonArray& published,
                 const QVector<LiveSessions::Entry>& liveEntries = {}) {
  QJsonObject active;
  QJsonArray clients;
  for (const auto& query : {QString("clients"), QString("activewindow")}) {
    QProcess process; process.setProcessEnvironment(environment);
    process.start("hyprctl", {"-j", query});
    if (!process.waitForFinished(300)) { process.kill(); process.waitForFinished(100); return false; }
    const auto document = QJsonDocument::fromJson(process.readAllStandardOutput());
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || document.isNull()) return false;
    if (query == "clients") clients = document.array(); else active = document.object();
  }
  const auto current = snapshot(active, clients, {}, published, liveEntries);
  return current.session.isEmpty() && !current.locked;
}
}

ResidentGuide::ResidentGuide(std::shared_ptr<LiveSessions::Store> liveSessions, QObject* parent)
    : QObject(parent), m_guide(nullptr, InGameGuide::HostCallbacks{}, true),
      m_liveSessions(std::move(liveSessions)) {
  const auto paths = GuidePlugin::defaultPaths(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation),
      QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation), QCoreApplication::applicationDirPath());
  m_guide.setPluginPaths(paths);
  QFile config(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/omakade/config.toml");
  const bool couch = config.open(QIODevice::ReadOnly) && QRegularExpression("(?m)^couch_mode_enabled\\s*=\\s*true\\s*$").match(QString::fromUtf8(config.read(128 * 1024))).hasMatch();
  m_guide.setContext({{"scale", couch ? 1.7 : 1.0}});
  m_guide.setAchievementDatabase(SessionDatabase::defaultDatabasePath());
  m_guide.setInjectedInputEnabled(QCoreApplication::arguments().contains("--guide-input-test"));
  m_control.setSocketOptions(QLocalServer::UserAccessOption);
  if (!m_guide.available()) return;
  QLocalServer::removeServer(GuideClient::socketPath());
  if (!m_control.listen(GuideClient::socketPath())) { qWarning("Guide: resident control unavailable"); return; }
  connect(&m_control, &QLocalServer::newConnection, this, [this] {
    while (auto* socket = m_control.nextPendingConnection()) {
      auto buffer = std::make_shared<QByteArray>();
      connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer] {
        buffer->append(socket->readAll());
        if (buffer->size() > 65536) { socket->abort(); return; }
        if (!buffer->contains('\n')) return;
        const auto data = QJsonDocument::fromJson(buffer->left(buffer->indexOf('\n'))).object();
        buffer->clear();
        const auto respond = [this, socket, data] {
          socket->write(QJsonDocument(command(data)).toJson(QJsonDocument::Compact) + '\n'); socket->flush(); socket->disconnectFromServer();
        };
        const auto action = data.value("action").toString();
        const bool reconcile = action == "shortcut" && !m_guide.showing() && !m_guide.hasGame();
        if ((!m_ready || reconcile) && !m_environment.value("HYPRLAND_INSTANCE_SIGNATURE").isEmpty() &&
            (action == "shortcut" || action == "toggle")) {
          // A cache miss is reconciled from queries started after this request. An
          // already-running stale poll must not turn a newly launched game into GUI fallback.
          const int needed = m_refreshGeneration + (reconcile ? 1 : 0);
          auto replied = std::make_shared<bool>(false);
          connect(this, &ResidentGuide::snapshotReady, socket, [this, respond, needed, replied] {
            if (*replied) return;
            if (m_refreshGeneration < needed) { QTimer::singleShot(0, this, &ResidentGuide::refresh); return; }
            *replied = true; respond();
          });
          // End ownership before the client's 2 s deadline. A late snapshot
          // cannot summon a guide after the caller has selected its fallback.
          QTimer::singleShot(1500, socket, [socket, replied] {
            if (*replied) return;
            *replied = true;
            socket->write("{\"result\":\"preparing\"}\n"); socket->flush(); socket->disconnectFromServer();
          });
          refresh();
        } else respond();
      });
      connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
      QTimer::singleShot(2500, socket, [socket] { socket->abort(); socket->deleteLater(); });
    }
  });
  m_highlights = std::make_unique<HighlightService>(HighlightService::defaultEnvironment());
  // An open Omakade window lists the new clip on the game's page; also refresh guide
  // achievements in case an achievement unlock triggered the clip.
  connect(m_highlights.get(), &HighlightService::clipSaved, this, [this] {
    AppNotify::send("clips-changed");
    m_guide.invalidateAchievements();
  });
  connect(m_highlights.get(), &HighlightService::statusChanged, this, [this] {
    m_guide.setHighlights(m_highlights->guideStatus());
  });
  m_ask = std::make_unique<AskService>(AskService::defaultEnvironment());
  connect(m_ask.get(), &AskService::statusChanged, this, [this] {
    m_guide.setAsk(m_ask->guideStatus());
  });
  m_askHistoryPool.setMaxThreadCount(1);
  const auto enqueueAskHistoryPurge = [this] {
    (void)QtConcurrent::run(&m_askHistoryPool, [] {
      const QString dbPath = SessionDatabase::defaultDatabasePath();
      if (!QFileInfo::exists(dbPath)) return;
      const QString conn = QStringLiteral("omakade-ask-purge-") +
                           QUuid::createUuid().toString(QUuid::WithoutBraces);
      const auto cleanup = qScopeGuard([conn] { QSqlDatabase::removeDatabase(conn); });
      {
        QSqlDatabase db;
        if (!SessionDatabase::open(db, dbPath, conn)) return;
        QSqlQuery q(db);
        if (q.exec(QStringLiteral("BEGIN IMMEDIATE"))) {
          QSqlQuery check(db);
          if (check.exec(QStringLiteral(
                  "SELECT 1 FROM sqlite_master WHERE type='table' AND name='ask_history'")) &&
              check.next()) {
            if (!q.exec(QStringLiteral("DELETE FROM ask_history"))) {
              qWarning("Guide: failed to purge ask_history");
              q.exec(QStringLiteral("ROLLBACK"));
              db.close();
              return;
            }
          }
          q.exec(QStringLiteral("COMMIT"));
        }
        db.close();
      }
    });
  };
  // Reconcile disabled state on startup so Ask history is purged even if Ask was turned off
  // while omakade-sessiond was stopped.
  if (!m_ask->isEnabled()) enqueueAskHistoryPurge();

  connect(m_ask.get(), &AskService::gameChanged, this,
          [this](const AskService::Game& game, quint64 generation) {
            if (game.source.isEmpty() || game.appId.isEmpty()) return;
            const QString source = nonNullText(game.source);
            const QString runner = nonNullText(game.runner);
            const QString appId = nonNullText(game.appId);
            auto* watcher = new QFutureWatcher<QList<AskAgent::Turn>>(this);
            connect(watcher, &QFutureWatcher<QList<AskAgent::Turn>>::finished, this,
                    [this, watcher, game, generation] {
                      const auto turns = watcher->result();
                      watcher->deleteLater();
                      if (m_ask && !turns.isEmpty()) {
                        m_ask->setConversationHistory(game, turns, generation);
                      }
                    });
            watcher->setFuture(QtConcurrent::run(&m_askHistoryPool, [source, runner, appId] {
              QList<AskAgent::Turn> turns;
              const QString conn = QStringLiteral("omakade-ask-load-") +
                                   QUuid::createUuid().toString(QUuid::WithoutBraces);
              const auto cleanup = qScopeGuard([conn] { QSqlDatabase::removeDatabase(conn); });
              {
                QSqlDatabase db;
                if (!SessionDatabase::open(db, SessionDatabase::defaultDatabasePath(), conn)) {
                  return turns;
                }
                QSqlQuery q(db);
                q.prepare(QStringLiteral(
                    "SELECT question, answer FROM ask_history "
                    "WHERE source = ? AND runner = ? AND app_id = ? ORDER BY id DESC LIMIT 6"));
                q.addBindValue(source);
                q.addBindValue(runner);
                q.addBindValue(appId);
                if (q.exec()) {
                  QList<QPair<QString, QString>> rows;
                  while (q.next()) rows.append({q.value(0).toString(), q.value(1).toString()});
                  for (qsizetype i = rows.size() - 1; i >= 0; --i) {
                    turns.append({QStringLiteral("user"), rows.at(i).first});
                    turns.append({QStringLiteral("assistant"), rows.at(i).second});
                  }
                }
                db.close();
              }
              return turns;
            }));
          });
  connect(m_ask.get(), &AskService::conversationCleared, this, [this](const AskService::Game& game) {
    if (game.source.isEmpty() || game.appId.isEmpty()) return;
    const QString source = nonNullText(game.source);
    const QString runner = nonNullText(game.runner);
    const QString appId = nonNullText(game.appId);
    (void)QtConcurrent::run(&m_askHistoryPool, [source, runner, appId] {
      const QString conn = QStringLiteral("omakade-ask-clear-") +
                           QUuid::createUuid().toString(QUuid::WithoutBraces);
      const auto cleanup = qScopeGuard([conn] { QSqlDatabase::removeDatabase(conn); });
      {
        QSqlDatabase db;
        if (!SessionDatabase::open(db, SessionDatabase::defaultDatabasePath(), conn)) return;
        QSqlQuery q(db);
        if (q.exec(QStringLiteral("BEGIN IMMEDIATE"))) {
          QSqlQuery check(db);
          if (check.exec(QStringLiteral(
                  "SELECT 1 FROM sqlite_master WHERE type='table' AND name='ask_history'")) &&
              check.next()) {
            q.prepare(QStringLiteral(
                "DELETE FROM ask_history WHERE source = ? AND runner = ? AND app_id = ?"));
            q.addBindValue(source);
            q.addBindValue(runner);
            q.addBindValue(appId);
            if (!q.exec()) {
              qWarning("Guide: failed to clear ask_history for game");
              q.exec(QStringLiteral("ROLLBACK"));
              db.close();
              return;
            }
          }
          q.exec(QStringLiteral("COMMIT"));
        }
        db.close();
      }
    });
  });
  connect(m_ask.get(), &AskService::disabled, this, enqueueAskHistoryPurge);
  connect(m_ask.get(), &AskService::answerRecorded, this,
          [this](const AskService::Game& game, const QString& question, const QString& answer,
                 const QString& mode) {
            if (game.source.isEmpty() || game.appId.isEmpty() || answer.trimmed().isEmpty()) return;
            const QString source = nonNullText(game.source);
            const QString runner = nonNullText(game.runner);
            const QString appId = nonNullText(game.appId);
            const QString title = nonNullText(game.title);
            const QString cleanQ = nonNullText(question).left(400);
            const QString cleanA = nonNullText(answer).left(2000);
            const QString cleanMode = nonNullText(mode);
            (void)QtConcurrent::run(
                &m_askHistoryPool, [source, runner, appId, title, cleanQ, cleanA, cleanMode] {
              const QString conn = QStringLiteral("omakade-ask-log-") +
                                   QUuid::createUuid().toString(QUuid::WithoutBraces);
              const auto cleanup = qScopeGuard([conn] { QSqlDatabase::removeDatabase(conn); });
              {
                QSqlDatabase db;
                if (!SessionDatabase::open(db, SessionDatabase::defaultDatabasePath(), conn)) return;
                QSqlQuery q(db);
                if (!q.exec(QStringLiteral("BEGIN IMMEDIATE"))) {
                  db.close();
                  return;
                }
                const auto abortTx = [&] {
                  QSqlQuery rb(db);
                  rb.exec(QStringLiteral("ROLLBACK"));
                  db.close();
                };
                if (!q.exec(QStringLiteral(
                        "CREATE TABLE IF NOT EXISTS ask_history ("
                        "id INTEGER PRIMARY KEY AUTOINCREMENT, "
                        "source TEXT NOT NULL, runner TEXT NOT NULL DEFAULT '', "
                        "app_id TEXT NOT NULL, title TEXT NOT NULL DEFAULT '', "
                        "question TEXT NOT NULL, answer TEXT NOT NULL, "
                        "mode TEXT NOT NULL, created_at INTEGER NOT NULL)")) ||
                    !q.exec(QStringLiteral(
                        "CREATE INDEX IF NOT EXISTS ask_history_game_id "
                        "ON ask_history(source, runner, app_id, id)"))) {
                  abortTx();
                  return;
                }
                q.prepare(QStringLiteral(
                    "INSERT INTO ask_history(source, runner, app_id, title, question, answer, "
                    "mode, created_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?)"));
                q.addBindValue(source);
                q.addBindValue(runner);
                q.addBindValue(appId);
                q.addBindValue(title);
                q.addBindValue(cleanQ);
                q.addBindValue(cleanA);
                q.addBindValue(cleanMode);
                q.addBindValue(QDateTime::currentSecsSinceEpoch());
                if (!q.exec()) {
                  abortTx();
                  return;
                }
                // Keep a bounded rolling local log (newest 20 exchanges per game) atomically.
                q.prepare(QStringLiteral(
                    "DELETE FROM ask_history WHERE source = ? AND runner = ? AND app_id = ? "
                    "AND id NOT IN (SELECT id FROM ask_history "
                    "WHERE source = ? AND runner = ? AND app_id = ? ORDER BY id DESC LIMIT 20)"));
                q.addBindValue(source);
                q.addBindValue(runner);
                q.addBindValue(appId);
                q.addBindValue(source);
                q.addBindValue(runner);
                q.addBindValue(appId);
                if (!q.exec() || !q.exec(QStringLiteral("COMMIT"))) {
                  abortTx();
                  return;
                }
                db.close();
              }
            });
          });
  connect(&m_guide, &InGameGuide::askRequested, this,
          [this](const QString& mode, const QString& image, const QString& question) {
            if (m_ask) m_ask->ask(mode, image, question);
          });
  connect(&m_guide, &InGameGuide::askClearRequested, this, [this] {
    if (m_ask) m_ask->clearConversation();
  });
  connect(&m_guide, &InGameGuide::askSaveNoteRequested, this,
          [this](const QString& text, const QVariantMap& session, const QVariantMap& metadata) {
            const QString source = nonNullText(session.value(QStringLiteral("source")).toString().trimmed());
            const QString runner = nonNullText(
                metadata.value(QStringLiteral("runner"), session.value(QStringLiteral("runner")))
                    .toString()
                    .trimmed());
            const QString rawAppId = nonNullText(
                metadata.value(QStringLiteral("appId")).toString().trimmed().isEmpty()
                    ? session.value(QStringLiteral("path")).toString().trimmed()
                    : metadata.value(QStringLiteral("appId")).toString().trimmed());
            const QString sessionPath =
                nonNullText(session.value(QStringLiteral("path")).toString().trimmed());
            const QString winePrefix =
                nonNullText(session.value(QStringLiteral("winePrefix")).toString().trimmed());
            QString snippet = text;
            snippet.replace(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]+")),
                            QStringLiteral(" "));
            snippet = snippet.simplified().left(2000);
            if (source.isEmpty() || rawAppId.isEmpty() || snippet.isEmpty() ||
                PersonalDataRules::hasDisallowedNoteControlCharacters(snippet)) {
              m_guide.notice(QStringLiteral("Could not save note"));
              return;
            }
            enum class SaveNoteOutcome { Saved, NotInLibrary, TooLong, StorageError };
            auto* watcher = new QFutureWatcher<SaveNoteOutcome>(this);
            connect(watcher, &QFutureWatcher<SaveNoteOutcome>::finished, this, [this, watcher] {
              const auto outcome = watcher->result();
              watcher->deleteLater();
              if (outcome == SaveNoteOutcome::Saved) {
                m_guide.invalidateAchievements();
                m_guide.notice(QStringLiteral("Saved to Notes"));
              } else if (outcome == SaveNoteOutcome::NotInLibrary) {
                m_guide.notice(QStringLiteral("Could not save note"),
                               QStringLiteral("Notes are available for library games"));
              } else if (outcome == SaveNoteOutcome::TooLong) {
                m_guide.notice(QStringLiteral("Could not save note"),
                               QStringLiteral("Game note limit reached"));
              } else {
                m_guide.notice(QStringLiteral("Could not save note"),
                               QStringLiteral("Library storage unavailable"));
              }
            });
            watcher->setFuture(
                QtConcurrent::run([source, runner, rawAppId, sessionPath, winePrefix, snippet] {
              const QString conn = QStringLiteral("omakade-ask-note-") +
                                   QUuid::createUuid().toString(QUuid::WithoutBraces);
              const auto cleanup = qScopeGuard([conn] { QSqlDatabase::removeDatabase(conn); });
              SaveNoteOutcome outcome = SaveNoteOutcome::StorageError;
              bool committed = false;
              {
                QSqlDatabase db;
                if (!SessionDatabase::open(db, SessionDatabase::defaultDatabasePath(), conn)) {
                  return SaveNoteOutcome::StorageError;
                }
                const auto resolved = resolveLibraryNoteIdentity(db, source, runner, rawAppId,
                                                                 sessionPath, winePrefix);
                if (resolved.status == LibraryNoteResolveResult::Status::StorageError) {
                  db.close();
                  return SaveNoteOutcome::StorageError;
                }
                if (resolved.status != LibraryNoteResolveResult::Status::Found) {
                  db.close();
                  return SaveNoteOutcome::NotInLibrary;
                }
                QSqlQuery q(db);
                if (!q.exec(QStringLiteral("BEGIN IMMEDIATE"))) {
                  db.close();
                  return SaveNoteOutcome::StorageError;
                }
                const auto rollbackAndClose = [&](SaveNoteOutcome res) {
                  QSqlQuery rb(db);
                  rb.exec(QStringLiteral("ROLLBACK"));
                  db.close();
                  return res;
                };
                if (!q.exec(QStringLiteral(
                        "CREATE TABLE IF NOT EXISTS game_notes ("
                        "source TEXT NOT NULL, runner TEXT NOT NULL DEFAULT '', "
                        "app_id TEXT NOT NULL, note TEXT NOT NULL DEFAULT '', "
                        "updated_at INTEGER NOT NULL DEFAULT 0, "
                        "PRIMARY KEY(source, runner, app_id))"))) {
                  return rollbackAndClose(SaveNoteOutcome::StorageError);
                }

                // Collect linked installation group members (matching UnifiedGameModel::setGameNote)
                // so linked games never diverge or lose notes across primary/secondary entries.
                QVector<LibraryNoteKey> targets;
                QSqlQuery tblCheck(db);
                if (tblCheck.exec(QStringLiteral(
                        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='game_link_members'")) &&
                    tblCheck.next()) {
                  QSqlQuery lq(db);
                  lq.prepare(QStringLiteral(
                      "SELECT m2.source, m2.runner, m2.app_id "
                      "FROM game_link_members m1 "
                      "JOIN game_link_members m2 ON m1.group_id = m2.group_id "
                      "WHERE m1.source = ? AND m1.runner = ? AND m1.app_id = ? "
                      "ORDER BY m2.is_primary DESC, m2.source, m2.runner, m2.app_id"));
                  lq.addBindValue(resolved.key.source);
                  lq.addBindValue(resolved.key.runner);
                  lq.addBindValue(resolved.key.appId);
                  if (!lq.exec()) return rollbackAndClose(SaveNoteOutcome::StorageError);
                  while (lq.next()) {
                    targets.append({nonNullText(lq.value(0).toString()),
                                    nonNullText(lq.value(1).toString()),
                                    nonNullText(lq.value(2).toString())});
                  }
                }
                if (targets.isEmpty()) targets.append(resolved.key);

                QString existing;
                for (const LibraryNoteKey& member : targets) {
                  QSqlQuery rq(db);
                  rq.prepare(QStringLiteral(
                      "SELECT note FROM game_notes WHERE source = ? AND runner = ? AND app_id = ? "
                      "LIMIT 1"));
                  rq.addBindValue(member.source);
                  rq.addBindValue(member.runner);
                  rq.addBindValue(member.appId);
                  if (!rq.exec()) return rollbackAndClose(SaveNoteOutcome::StorageError);
                  if (rq.next()) {
                    const QString candidate = nonNullText(rq.value(0).toString());
                    if (!candidate.trimmed().isEmpty()) {
                      existing = candidate;
                      break;
                    }
                  }
                }

                const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("MMM d"));
                const QString line = QStringLiteral("[%1] %2").arg(stamp, snippet);
                // Deduplicate rapid double-clicks on Save to Notes.
                if (existing.trimmed().endsWith(line) || existing.trimmed().endsWith(snippet)) {
                  if (!q.exec(QStringLiteral("COMMIT"))) {
                    return rollbackAndClose(SaveNoteOutcome::StorageError);
                  }
                  db.close();
                  return SaveNoteOutcome::Saved;
                }
                // Join with a single-line separator so GameDetails' TextField displays the whole
                // note cleanly while NotesView wraps it naturally.
                const QString combined = existing.trimmed().isEmpty()
                                             ? line
                                             : (existing.trimmed() + QStringLiteral(" | ") + line);
                if (combined.size() > PersonalDataRules::kMaxGameNoteLength ||
                    PersonalDataRules::hasDisallowedNoteControlCharacters(combined)) {
                  return rollbackAndClose(SaveNoteOutcome::TooLong);
                }
                const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
                for (const LibraryNoteKey& member : targets) {
                  q.prepare(QStringLiteral(
                      "INSERT INTO game_notes(source, runner, app_id, note, updated_at) "
                      "VALUES(?, ?, ?, ?, ?) "
                      "ON CONFLICT(source, runner, app_id) DO UPDATE SET note = excluded.note, "
                      "updated_at = excluded.updated_at"));
                  q.addBindValue(member.source);
                  q.addBindValue(member.runner);
                  q.addBindValue(member.appId);
                  q.addBindValue(combined);
                  q.addBindValue(nowSec);
                  if (!q.exec()) return rollbackAndClose(SaveNoteOutcome::StorageError);
                }
                if (!q.exec(QStringLiteral("COMMIT"))) {
                  return rollbackAndClose(SaveNoteOutcome::StorageError);
                }
                committed = true;
                outcome = SaveNoteOutcome::Saved;
                db.close();
              }
              if (committed) AppNotify::send("notes-changed");
              return outcome;
            }));
          });
  connect(&m_guide, &InGameGuide::screenshotSaved, this,
          [](const QString& path, const QVariantMap& session, const QVariantMap& metadata) {
            const QString source = session.value(QStringLiteral("source")).toString();
            const QString gameKey = !session.value(QStringLiteral("path")).toString().isEmpty()
                                        ? session.value(QStringLiteral("path")).toString()
                                        : metadata.value(QStringLiteral("appId")).toString();
            const QString title = !metadata.value(QStringLiteral("title")).toString().isEmpty()
                                      ? metadata.value(QStringLiteral("title")).toString()
                                      : session.value(QStringLiteral("name")).toString();
            if (gameKey.isEmpty()) return;
            (void)QtConcurrent::run([path, source, gameKey, title] {
              const QString conn = QStringLiteral("omakade-guide-shot-") +
                                   QUuid::createUuid().toString(QUuid::WithoutBraces);
              bool recorded = false;
              {
                QSqlDatabase db;
                if (SessionDatabase::open(db, SessionDatabase::defaultDatabasePath(), conn)) {
                  const auto shot = MediaLibrary::recordScreenshot(db, path, source, gameKey, title);
                  recorded = shot.id > 0;
                  db.close();
                }
              }
              QSqlDatabase::removeDatabase(conn);
              if (recorded) AppNotify::send("clips-changed");
            });
          });
  connect(&m_guide, &InGameGuide::gameExited, this, [this] {
    if (m_ask) m_ask->follow({});
    if (m_highlights) m_highlights->follow({});
  });
  connect(&m_guide, &InGameGuide::highlightRequested, this, [this](qint64 openMs) {
    // The clip ends where the game was when the guide was summoned, not on the card.
    m_highlights->clip(QStringLiteral("button"), {}, [this](const ClipLibrary::Clip& clip, const QString& error) {
      if (clip.path.isEmpty()) m_guide.notice(QStringLiteral("Clip not saved"), error);
      else m_guide.notice(QStringLiteral("Clip saved"), QStringLiteral("%1 s in Videos").arg(clip.seconds));
    }, openMs);
  });
  connect(&m_guide, &InGameGuide::summonFailed, this, &ResidentGuide::fallback);
  connect(&m_guide, &InGameGuide::desktopRequested, this, [this] { launch("--game-mode-desktop"); });
  m_refresh.setInterval(5000);
  connect(&m_refresh, &QTimer::timeout, this, &ResidentGuide::refresh);
  m_debounce.setSingleShot(true); m_debounce.setInterval(40);
  connect(&m_debounce, &QTimer::timeout, this, &ResidentGuide::refresh);
  connect(&m_events, &QLocalSocket::connected, this, [this] { m_reconnect.stop(); refresh(); });
  connect(&m_events, &QLocalSocket::readyRead, this, [this] {
    m_eventBuffer += m_events.readAll();
    if (m_eventBuffer.size() > 65536) m_eventBuffer.clear();
    while (m_eventBuffer.contains('\n')) {
      const int end = m_eventBuffer.indexOf('\n');
      const auto event = m_eventBuffer.left(end).split('>').first(); m_eventBuffer.remove(0, end + 1);
      if (event.startsWith("activewindow") || event == "openwindow" || event == "closewindow" || event == "fullscreen" ||
          event.startsWith("workspace") || event.startsWith("monitor") || event.startsWith("lock")) {
        ++*m_desktopGeneration; m_debounce.start();
      }
    }
  });
  connect(&m_events, &QLocalSocket::disconnected, this, [this] { m_reconnect.start(); });
  connect(&m_events, &QLocalSocket::errorOccurred, this, [this] { m_reconnect.start(); });
  m_reconnect.setInterval(5000);
  connect(&m_reconnect, &QTimer::timeout, this, &ResidentGuide::connectEvents);
  connectEvents(); refresh();
}

void ResidentGuide::connectEvents() {
  if (m_resolving || m_events.state() == QLocalSocket::ConnectedState) return;
  m_resolving = true;
  auto* watcher = new QFutureWatcher<QProcessEnvironment>(this);
  connect(watcher, &QFutureWatcher<QProcessEnvironment>::finished, this, [this, watcher] {
    if (m_environment != watcher->result()) ++*m_desktopGeneration;
    m_environment = watcher->result(); watcher->deleteLater(); m_resolving = false;
    m_guide.setDesktopEnvironment(m_environment);
    const auto signature = m_environment.value("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty()) { m_reconnect.start(); return; }
    m_events.abort();
    m_events.connectToServer(m_environment.value("XDG_RUNTIME_DIR") + "/hypr/" + signature + "/.socket2.sock");
    refresh();
  });
  watcher->setFuture(QtConcurrent::run([environment = m_environment] { return GuideEnvironment::resolve(environment); }));
}

void ResidentGuide::fallback() { launch("--game-mode-fallback"); }

void ResidentGuide::launch(const QString& argument) {
  const auto adjacent = QCoreApplication::applicationDirPath() + "/omakade";
  const auto executable = QFileInfo(adjacent).isExecutable() ? adjacent : QString("omakade");
  // Hyprland owns the launched library and its descendants, outside sessiond's
  // service cgroup. A recorder restart must never kill the user's game.
  auto quotedExecutable = executable; quotedExecutable.replace('\'', QString("'\\''"));
  const auto command = "'" + quotedExecutable + "' " + argument;
  auto* process = new QProcess(this); process->setProcessEnvironment(m_environment);
  connect(process, &QProcess::finished, process, [process](int code, QProcess::ExitStatus status) {
    if (status != QProcess::NormalExit || code != 0 || process->readAllStandardOutput().trimmed() != "ok")
      qWarning("Guide: Hyprland could not launch the library");
    process->deleteLater();
  });
  connect(process, &QProcess::errorOccurred, process, [process] { process->deleteLater(); });
  QTimer::singleShot(2000, process, [process] { process->kill(); });
  process->start("hyprctl", {"eval", "hl.exec_cmd(" + HyprlandEval::luaString(command) + ")"});
}
QJsonObject ResidentGuide::command(const QJsonObject& data) {
  const auto action = data.value("action").toString();
  QJsonObject reply{{"result", "handled"}};
  if (action == "status") {
    reply.insert("opened", m_guide.opened()); reply.insert("usable", m_guide.usable()); reply.insert("hasGame", m_guide.hasGame()); reply.insert("ready", m_ready);
    reply.insert("version", QStringLiteral(OMAKADE_VERSION));
  } else if (action == "prepare") refresh();
  else if (action == "publish") {
    const auto published = data.value("sessions").toArray();
    const bool changed = sessionIdentities(published) != sessionIdentities(m_published);
    if (changed) ++*m_desktopGeneration;
    m_published = published; m_guide.setContext(data.value("context").toObject());
    // Game Mode is back after the guide's Desktop: put the game in front and reopen the guide.
    const auto context = data.value("context").toObject();
    if (m_reopenClock.isValid() && context.value("gameModeActive").toBool() && !context.value("gameModeParked").toBool()) {
      if (m_reopenClock.elapsed() < 8000) m_guide.reopen(m_reopenNode);
      m_reopenClock.invalidate(); m_reopenNode.clear();
    }
    if (changed || !m_ready) refresh();
  }
  else if (action == "close") m_guide.close();
  else if (action == "refresh-highlights") {
    if (m_highlights) m_highlights->refreshRecorder();
  }
  else if (action == "clip") {
    if (!m_highlights) return {{"result", "unavailable"}, {"reason", "The in-game guide is not available"}};
    const QString reason = m_highlights->unavailableReason();
    if (!reason.isEmpty()) {
      m_highlights->clip(QStringLiteral("button")); // Says why, in a notification.
      return {{"result", "unavailable"}, {"reason", reason}};
    }
    // A clip asked for while the guide is up ends where the game was when it was summoned.
    m_highlights->clip(QStringLiteral("button"), {}, {}, m_guide.showing() ? m_guide.summonElapsedMs() : 0);
  }
  else if (action == "shortcut" || action == "toggle") {
    const bool guideOnly = data.value("guideOnly").toBool();
    if (m_environment.value("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()) {
      return {{"result", guideOnly ? "unavailable" : "fallback"}};
    }
    const auto requested = data.value("requestNs").toString().toLongLong();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    qInfo("Guide timing: resident request origin=%s guideOnly=%d ipc_ms=%.3f", qPrintable(action),
          guideOnly ? 1 : 0, requested > 0 ? (now - requested) / 1000000.0 : 0.0);
    if (m_locked) return {{"result", "locked"}};
    // Parked from the guide's Desktop: come back to the game with the guide open (never on guideOnly).
    if (!guideOnly && action == "shortcut" && !m_guide.showing() && m_guide.returnPending()) {
      const auto node = data.value("node").toString();
      static const QRegularExpression device("^event[0-9]+$");
      m_reopenNode = device.match(node).hasMatch() ? node : QString();
      m_reopenClock.start();
      launch("--game-mode-return");
      return reply;
    }
    if (!m_ready) return {{"result", "preparing"}};
    const bool guideHome = homeButtonOpensGuide();
    if (guideOnly) {
      if (!m_guide.showing()) {
        if (!m_guide.usable() || !guideHome) return {{"result", "disabled"}};
        if (m_guide.gameModeParked() && !m_gameFocused) return {{"result", "parked"}};
        if (!m_guide.hasGame()) return {{"result", "no-game"}};
      }
      // Never fall back to Game Mode on shell summon failure for guide-only requests.
      m_guide.toggle(data.value("node").toString(), false);
      return reply;
    }
    // A controller's Home with no game does what Start does in Omakade: fullscreen in
    // place and back. Over a game in view it opens the guide, even while Game Mode is
    // parked, as when the game was started from the desktop.
    const bool controller = action == "shortcut" && !data.value("node").toString().isEmpty();
    if (controller && guideHome && !m_guide.showing() && !m_guide.hasGame()) return {{"result", "fullscreen"}};
    // No game, a disabled plugin, a parked Game Mode session with its game out of view or
    // the 1.15 setting: the shortcut does what it did in 1.15.
    if (!m_guide.showing() && (!m_guide.hasGame() || !m_guide.usable() ||
                               (m_guide.gameModeParked() && !(controller && m_gameFocused)) || !guideHome))
      return {{"result", "fallback"}};
    if (action == "toggle" && !m_guide.usable()) return {{"result", "unavailable"}};
    m_guide.toggle(data.value("node").toString(), action == "shortcut");
  } else reply.insert("result", "unavailable");
  return reply;
}
void ResidentGuide::refresh() {
  if (m_environment.value("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()) {
    ++m_refreshGeneration; m_ready = false; emit snapshotReady(); return;
  }
  if (m_guide.showing()) return;
  if (m_refreshing) { m_refreshPending = true; return; }
  m_refreshing = true;
  ++m_refreshGeneration;
  struct Queries { QJsonObject active; QJsonArray clients, monitors; int left = 3; bool ok = true; };
  auto queries = std::make_shared<Queries>();
  for (const auto& query : {QString("activewindow"), QString("clients"), QString("monitors")}) {
    auto* process = new QProcess(this);
    auto done = std::make_shared<bool>(false);
    const auto complete = [this, process, queries, query, done] {
      if (*done) return;
      *done = true;
      const auto document = QJsonDocument::fromJson(process->readAllStandardOutput());
      queries->ok = queries->ok && process->exitStatus() == QProcess::NormalExit && process->exitCode() == 0 && !document.isNull();
      if (query == "activewindow") queries->active = document.object();
      else if (query == "clients") queries->clients = document.array(); else queries->monitors = document.array();
      process->deleteLater();
      if (--queries->left) return;
      if (!queries->ok) {
        m_refreshing = false; m_ready = false;
        emit snapshotReady();
        if (m_refreshPending) { m_refreshPending = false; m_debounce.start(); }
        return; // Unknown compositor state is never permission to provision mid-game.
      }
      auto* watcher = new QFutureWatcher<Snapshot>(this);
      connect(watcher, &QFutureWatcher<Snapshot>::finished, this, [this, watcher] {
        const auto result = watcher->result(); watcher->deleteLater(); m_refreshing = false; m_ready = true; m_locked = result.locked; m_gameFocused = result.focused;
        if (!m_guide.showing()) {
          m_guide.setSnapshot(result.session, result.metadata, result.output, result.window);
          if (m_highlights) m_highlights->follow(HighlightService::gameFrom(result.session, result.metadata, result.output));
          if (m_ask) m_ask->follow(AskService::gameFrom(result.session, result.metadata));
        }
        if (m_guide.hasGame()) m_refresh.start(); else m_refresh.stop();
        emit snapshotReady();
        if (m_refreshPending) { m_refreshPending = false; m_debounce.start(); }
        // This is the only provisioning path. Never mutate a plugin directory mid-game, and
        // never read shared retry state while a worker is already active.
        if (!m_provisioned && !m_provisioning && result.session.isEmpty() &&
            !m_environment.value("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()) {
          const auto pluginPaths = GuidePlugin::defaultPaths(
              QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation),
              QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation),
              QCoreApplication::applicationDirPath());
          const bool hasMarker = QFileInfo::exists(pluginPaths.markerPath);
          const bool canRetry =
              m_provisionRetry->configErrors < 3 &&
              (m_provisionRetry->pendingBarStrip
                   ? (m_provisionRetry->barStripAttempts < 3)
                   : (hasMarker ? (m_provisionRetry->reloadAttempts < 3)
                                : (m_provisionRetry->attempts < 3 && m_provisionRetry->reloadAttempts < 3)));
          if (canRetry) {
            m_provisioning = true;
            GuidePlugin::ensureAsync(pluginPaths, this, [this, pluginPaths](bool ok) {
                m_provisioned = ok;
                const bool marked = QFileInfo::exists(pluginPaths.markerPath);
                const bool explicitlyDisabled = GuidePlugin::explicitlyDisabled(pluginPaths);
                const bool stillCanRetry =
                    m_provisionRetry->configErrors < 3 &&
                    (m_provisionRetry->pendingBarStrip
                         ? (m_provisionRetry->barStripAttempts < 3)
                         : (marked ? (m_provisionRetry->reloadAttempts < 3)
                                   : (m_provisionRetry->attempts < 3 && m_provisionRetry->reloadAttempts < 3)));
                if (ok || explicitlyDisabled || !stillCanRetry) {
                  if (explicitlyDisabled) m_provisioned = true;
                  m_provisioning = false;
                } else {
                  const int delayMs = m_provisionRetry->lastLocked ? 30000 : 5000;
                  QTimer::singleShot(delayMs, this, [this] { m_provisioning = false; refresh(); });
                }
              }, m_provisionRetry, m_environment, [environment = m_environment, published = m_published,
                  liveSessions = m_liveSessions,
                  generation = m_desktopGeneration, observed = m_desktopGeneration->load()] {
                // A new GUI publication or window event invalidates the captured sessions.
                const auto live = liveSessions ? liveSessions->entries() : QVector<LiveSessions::Entry>{};
                return calmDesktop(environment, published, live) && generation->load() == observed;
              });
          }
        }
      });
      const auto live = m_liveSessions ? m_liveSessions->entries() : QVector<LiveSessions::Entry>{};
      watcher->setFuture(QtConcurrent::run([queries, published = m_published, live] {
        return snapshot(queries->active, queries->clients, queries->monitors, published, live);
      }));
    };
    connect(process, &QProcess::finished, this, [complete] { complete(); });
    connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) { if (error == QProcess::FailedToStart) complete(); });
    QTimer::singleShot(1000, process, [process] { process->kill(); });
    process->setProcessEnvironment(m_environment);
    process->start("hyprctl", {"-j", query});
  }
}

bool ResidentGuide::isLauncherPid(qint64 pid) {
  ProcessSnapshot process;
  QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
  if (pid <= 0 || !comm.open(QIODevice::ReadOnly)) return false;
  process.comm = QString::fromLocal8Bit(comm.readAll().trimmed());
  process.exePath = QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
  return ProcFs::isLauncherProcess(process);
}

bool ResidentGuide::isWrapperPid(qint64 pid) {
  if (pid <= 1) return false;
  const QString base = QStringLiteral("/proc/%1").arg(pid);
  if (QFileInfo(base).ownerId() != static_cast<uint>(::geteuid())) return false;
  auto matchesGamescope = [](QByteArrayView name) {
    constexpr QByteArrayView kDeleted(" (deleted)");
    if (name.endsWith(kDeleted)) name = name.first(name.size() - kDeleted.size());
    const qsizetype slash = name.lastIndexOf('/');
    if (slash >= 0) name = name.mid(slash + 1);
    return name == "gamescope" || name == "gamescope-wl";
  };
  char target[4096];
  const ssize_t len =
      ::readlink((base + QStringLiteral("/exe")).toUtf8().constData(), target, sizeof(target) - 1);
  if (len > 0 && matchesGamescope(QByteArrayView(target, len))) return true;
  QFile comm(base + QStringLiteral("/comm"));
  if (comm.open(QIODevice::ReadOnly) && matchesGamescope(comm.readAll().trimmed())) return true;
  return false;
}

QVariantMap ResidentGuide::processSession(const QVariantList& candidates, const QJsonArray& clients,
                                          qint64 focusedPid, const WindowProcessLookup& lookup,
                                          const ProcessCheck& alive,
                                          const std::function<bool(qint64)>& launcher,
                                          const QHash<qint64, qint64>& parents,
                                          const std::function<bool(qint64)>& wrapper) {
  const auto live = [&alive](const QVariantMap& session) {
    return alive(session.value("pid").toLongLong(), session.value("procStart").toLongLong());
  };
  // Only a positively identified display wrapper (Gamescope) may stand in as the game's
  // window owner; never adopt a parent terminal or shell that launched an emulator.
  const auto under = [&parents, &wrapper](qint64 windowPid, qint64 sessionPid) {
    if (windowPid <= 1 || sessionPid == windowPid) return false;
    if (wrapper && !wrapper(windowPid)) return false;
    for (int depth = 0; depth < 4 && sessionPid > 1; ++depth) {
      sessionPid = parents.value(sessionPid);
      if (sessionPid == windowPid) return true;
    }
    return false;
  };
  for (const auto& candidate : candidates) {
    const auto session = candidate.toMap();
    if (session.value("pid").toLongLong() == focusedPid && !launcher(focusedPid) && live(session))
      return session;
  }
  QJsonArray prefixed;
  for (const auto& candidate : candidates)
    if (!candidate.toMap().value("winePrefix").toString().isEmpty() && live(candidate.toMap()))
      prefixed.append(QJsonObject::fromVariantMap(candidate.toMap()));
  if (!prefixed.isEmpty())
    if (auto session = prefixSession(prefixed, clients, focusedPid, lookup); !session.isEmpty())
      return session;
  for (const auto& candidate : candidates) {
    const auto session = candidate.toMap();
    const qint64 pid = session.value("pid").toLongLong();
    if (under(focusedPid, pid) && !launcher(pid) && live(session)) {
      auto matched = session;
      matched.insert("windowPid", focusedPid);
      return matched;
    }
  }
  // A running game behind another window remains a guide target. Require its actual window,
  // or the window of the wrapper it runs in.
  for (const bool descend : {false, true})
    for (const auto& candidate : candidates) {
      const auto session = candidate.toMap();
      const qint64 pid = session.value("pid").toLongLong();
      if (launcher(pid) || !live(session)) continue;
      for (const auto& value : clients) {
        const qint64 windowPid = value.toObject().value("pid").toInteger();
        if (descend ? under(windowPid, pid) : windowPid == pid) {
          auto matched = session;
          if (descend) matched.insert("windowPid", windowPid);
          return matched;
        }
      }
    }
  return {};
}

QVariantMap ResidentGuide::prefixSession(const QJsonArray& published, const QJsonArray& clients,
                                         qint64 focusedPid, const WindowProcessLookup& lookup) {
  const auto canonical = [](const QString& path) {
    const auto resolved = QFileInfo(path).canonicalFilePath();
    return resolved.isEmpty() ? QDir::cleanPath(path) : resolved;
  };
  QList<qint64> pids;
  for (const auto& value : clients) {
    const auto pid = value.toObject().value("pid").toInteger();
    if (pid <= 1 || pids.contains(pid)) continue;
    if (pid == focusedPid) pids.prepend(pid); else pids.append(pid);
  }
  for (const auto pid : std::as_const(pids)) {
    const auto process = lookup(pid);
    if (!process || process->winePrefix.isEmpty() ||
        process->program.startsWith(QStringLiteral("C:\\windows\\"), Qt::CaseInsensitive))
      continue;
    const auto prefix = canonical(process->winePrefix);
    for (const auto& value : published) {
      const auto launched = value.toObject();
      const auto launcherPrefix = launched.value("winePrefix").toString();
      if (launcherPrefix.isEmpty() || canonical(launcherPrefix) != prefix) continue;
      auto session = launched.toVariantMap();
      session.insert("launcherPid", session.value("pid"));
      session.insert("pid", pid);
      session.insert("procStart", process->procStart);
      return session;
    }
  }
  return {};
}

QVariantMap ResidentGuide::windowSession(const QJsonArray& published, const QJsonArray& clients,
                                         const QJsonObject& active, bool focusedOnly) {
  for (const auto& value : published) {
    const auto session = value.toObject();
    if (!WindowSession::isWindowSession(session)) continue;
    const auto address = session.value("address").toString();
    if (!WindowSession::validAddress(address)) continue;
    const auto client = WindowSession::find(clients, session.value("source").toString(), address);
    if (client.value("address").toString() != address) continue;
    if (focusedOnly && active.value("address").toString() != address) continue;
    auto result = session.toVariantMap();
    // Nothing of a window session is a process to follow, whatever was published with it.
    result.remove("pid");
    result.remove("procStart");
    return result;
  }
  return {};
}

std::optional<ResidentGuide::WindowProcess> ResidentGuide::readWindowProcess(qint64 pid) {
  const auto base = QStringLiteral("/proc/%1").arg(pid);
  if (pid <= 1 || QFileInfo(base).ownerId() != uint(::getuid())) return std::nullopt;
  QFile stat(base + "/stat");
  if (!stat.open(QIODevice::ReadOnly)) return std::nullopt;
  const auto raw = stat.readAll();
  const auto fields = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ');
  if (fields.size() < 20) return std::nullopt;
  WindowProcess process;
  process.procStart = fields[19].toLongLong();
  QFile cmdline(base + "/cmdline");
  if (cmdline.open(QIODevice::ReadOnly)) process.program = QString::fromLocal8Bit(cmdline.read(4096).split('\0').value(0));
  QFile environment(base + "/environ");
  if (environment.open(QIODevice::ReadOnly))
    for (const auto& field : environment.read(1024 * 1024).split('\0'))
      if (field.startsWith("WINEPREFIX=")) process.winePrefix = QString::fromLocal8Bit(field.mid(11));
  return process;
}

