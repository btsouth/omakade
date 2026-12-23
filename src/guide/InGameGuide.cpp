#include "guide/InGameGuide.h"
#include "ask/AskService.h"
#include "guide/GuidePayload.h"
#include "guide/GuideAnr.h"
#include "launch/RetroArchHome.h"
#include "sources/steam/ValveKeyValues.h"
#include "tracking/EpicGames.h"
#include "tracking/HyprlandEval.h"
#include "tracking/PlaySessionStore.h"
#include "tracking/ProcFs.h"
#include "tracking/SessionStopper.h"
#include "tracking/WindowSession.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QUrl>
#include <QRegularExpression>
#include <QDateTime>
#include <QLocale>
#include <QSqlQuery>
#include <QSqlDatabase>
#include <QJsonObject>
#include <functional>
#include <memory>
#include <QSettings>
#include <QSaveFile>
#include <QElapsedTimer>
#include <QThread>
#include <csignal>
#include <fcntl.h>
#include <linux/input.h>
#include <QStandardPaths>
#include <QUuid>
#include <unistd.h>
#include <chrono>
#include <QFutureWatcher>
#include <QScopeGuard>
#include <QtConcurrent>

namespace {
QString executable(const QString& name) {
  const auto adjacent = QCoreApplication::applicationDirPath() + '/' + name;
  return QFileInfo(adjacent).isExecutable() ? adjacent : QStandardPaths::findExecutable(name);
}
QString preferenceKey(const QVariantMap& session) {
  return QString::fromLatin1(session.value("source").toString().toUtf8().toHex()) + '/' +
         QString::fromLatin1(session.value("path").toString().toUtf8().toHex());
}
// The same game: the same process, or for a game followed by its window, the same window
// showing the same game.
bool sameGame(const QVariantMap& a, const QVariantMap& b) {
  const bool window = WindowSession::isWindowSession(a);
  if (window != WindowSession::isWindowSession(b)) return false;
  if (window)
    return a.value("address") == b.value("address") && a.value("source") == b.value("source") &&
           a.value("appId") == b.value("appId");
  return a.value("pid") == b.value("pid") && a.value("procStart") == b.value("procStart");
}
// Still running. A window session lives while its window does, which the snapshot follows:
// it has no process of its own to look at.
bool sessionLive(const QVariantMap& session) {
  return WindowSession::isWindowSession(session) ||
         ProcFs::processAlive(session.value("pid").toLongLong(), session.value("procStart").toLongLong());
}
bool acceptsAchievementIconUrl(const QUrl& url) {
  const QString host = url.host().toLower();
  return url.scheme() == QStringLiteral("https") &&
         (host == QStringLiteral("steamcdn-a.akamaihd.net") ||
          host == QStringLiteral("steamstatic.com") ||
          host.endsWith(QStringLiteral(".steamstatic.com")) ||
          host == QStringLiteral("media.retroachievements.org") ||
          host == QStringLiteral("images-eds-ssl.xboxlive.com") ||
          host == QStringLiteral("images-eds.xboxlive.com") ||
          host == QStringLiteral("shared-static-prod.epicgames.com"));
}

QStringList discoverSteamRoots() {
  const QString home = QDir::homePath();
  const QStringList candidates = {
      home + QStringLiteral("/.local/share/Steam"),
      home + QStringLiteral("/.steam/steam"),
      home + QStringLiteral("/.var/app/com.valvesoftware.Steam/data/Steam"),
  };
  QStringList roots;
  for (const QString& candidate : candidates) {
    if (QFileInfo::exists(candidate + QStringLiteral("/steamapps"))) {
      const QString canonical = QFileInfo(candidate).canonicalFilePath();
      roots.append(canonical.isEmpty() ? QDir::cleanPath(candidate) : canonical);
    }
  }
  roots.removeDuplicates();
  return roots;
}
} // namespace

InGameGuide::InGameGuide(PlaySessionStore* sessions, HostCallbacks host, bool enabled,
                          QObject* parent)
    : QObject(parent), m_sessions(sessions), m_host(std::move(host)), m_enabled(enabled) {
  connect(&m_playModes, &PlayModes::changed, this, &InGameGuide::updatePlayMode);
  m_socketPath = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                 QStringLiteral("/omakade-guide-%1").arg(::getuid());
  m_server.setSocketOptions(QLocalServer::UserAccessOption);
  if (enabled) {
    // A second Omakade that SingleInstance did not stop must not take over a live guide
    // socket: the shell would lose the running app's pad input.
    QLocalSocket probe;
    probe.connectToServer(m_socketPath);
    if (probe.waitForConnected(250)) {
      qWarning("Guide: another Omakade owns %s; the guide stays with it.", qPrintable(m_socketPath));
      m_enabled = false;
    } else {
      QLocalServer::removeServer(m_socketPath);
      m_enabled = m_server.listen(m_socketPath);
    }
  }
  connect(&m_server, &QLocalServer::newConnection, this, [this] {
    while (auto* socket = m_server.nextPendingConnection()) {
      auto buffer = std::make_shared<QByteArray>();
      auto authenticated = std::make_shared<QString>();
      connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer, authenticated] {
        buffer->append(socket->readAll());
        if (buffer->size() > 16384) { socket->abort(); return; }
        while (buffer->contains('\n')) {
          const auto end = buffer->indexOf('\n');
          const auto data = QJsonDocument::fromJson(buffer->left(end)).object();
          buffer->remove(0, end + 1);
          if (data.value("version") != QJsonValue(GuidePayload::kVersion) ||
              data.value("token").toString() != m_token || m_token.isEmpty()) continue;
          if (data.value("action") == "opened") { *authenticated = m_token; m_peer = socket; }
          message(data);
          if (data.value("action") == "inject") { socket->write("{\"ok\":true}\n"); socket->flush(); }
        }
      });
      connect(socket, &QLocalSocket::disconnected, this, [this, socket, authenticated] {
        if (!authenticated->isEmpty() && *authenticated == m_token && (m_opened || m_opening)) finishClose(true);
        socket->deleteLater();
      });
    }
  });
  connect(&m_input, &GuideInput::action, this, [this](const QString& action, const QString& family) {
    if (!m_opened && !m_opening) return;
    if (m_opening) {
      if (action == "b" || action == "guide" || action == "start") close();
      return;
    }
    if (m_family != family) {
      m_family = family;
      send({{"type", "update"}, {"payload", payload()}});
    }
    const auto received = QString::number(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (m_injectedInput && qEnvironmentVariableIsSet("OMAKADE_GUIDE_LEGACY_INPUT"))
      shell({"shell", "call", "omakade.guide", "input", QString::fromUtf8(QJsonDocument(QJsonObject{{"action", action}, {"receivedNs", received}}).toJson(QJsonDocument::Compact))});
    else send({{"type", "input"}, {"action", action}, {"receivedNs", received}});
  });
  connect(&m_art, &GuideArt::ready, this, [this](const QString& appId) {
    if (GuideArt::appId(m_session.value("source").toString(), m_metadata) != appId) return;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, appId] {
      if (GuideArt::appId(m_session.value("source").toString(), m_metadata) == appId) {
        m_metadata = watcher->result();
        if (m_opened || m_opening) send({{"type", "update"}, {"payload", payload()}});
      }
      watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([source = m_session.value("source").toString(), metadata = m_metadata] {
      return GuideArt::select(source, metadata, GuideArt::cacheRoot());
    }));
  });
  m_poll.setInterval(1000);
  connect(&m_poll, &QTimer::timeout, this, &InGameGuide::poll);
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &InGameGuide::close);

}

InGameGuide::~InGameGuide() { finishClose(false); if (m_testPadWriter >= 0) ::close(m_testPadWriter); }

void InGameGuide::setInjectedInputEnabled(bool enabled) {
  m_injectedInput = enabled;
  if (enabled && qEnvironmentVariableIsSet("OMAKADE_GUIDE_TEST_UNGRABBABLE")) {
    GuideInput::Access access;
    access.scan = [] {
      GuideListener::Controller pad;
      pad.node = "event-test"; pad.id = "test-pad"; pad.name = "Microsoft X-Box 360 pad";
      return QList<GuideListener::Controller>{pad};
    };
    access.open = [this](const QString&) {
          int pipe[2];
          if (::pipe2(pipe, O_NONBLOCK | O_CLOEXEC) != 0) return -1;
          if (m_testPadWriter >= 0) ::close(m_testPadWriter);
          m_testPadWriter = pipe[1];
          return pipe[0];
        };
    access.grab = [](int) { return false; };
    m_input.setAccess(std::move(access));
  }
}

void InGameGuide::refreshGame() {
  if (m_refreshing || !m_enabled || m_opened || m_opening) return;
  m_refreshing = true;
  auto* process = new QProcess(this);
  auto finished = std::make_shared<bool>(false);
  const auto complete = [this, process, finished](bool ok) {
    if (*finished) return;
    *finished = true; m_refreshing = false;
    const auto active = ok ? QJsonDocument::fromJson(process->readAllStandardOutput()).object() : QJsonObject{};
    process->deleteLater();
    QVariantMap chosen, metadata;
    const auto focusedPid = active.value("pid").toInteger();
    auto sessions = m_sessions ? m_sessions->nowPlaying() : QVariantList{};
    if (m_host.trackedGames) sessions.append(m_host.trackedGames());
    for (const auto& value : sessions) {
      const auto candidate = value.toMap();
      const bool focused = WindowSession::isWindowSession(candidate)
                               ? candidate.value("address").toString() == active.value("address").toString()
                               : candidate.value("pid").toLongLong() == focusedPid;
      if (focused) { chosen = candidate; break; }
    }
    if (chosen.isEmpty() && !sessions.isEmpty()) chosen = sessions.first().toMap();
    if (m_host.lookupMetadata && !chosen.isEmpty()) {
      metadata = m_host.lookupMetadata(chosen);
    }
    GameModeWindow window;
    if (WindowSession::isWindowSession(chosen)) {
      window.address = chosen.value("address").toString();
    } else if (focusedPid == chosen.value("pid").toLongLong()) {
      window.address = active.value("address").toString();
    }
    setSnapshot(chosen, metadata, m_host.sessionOutputName ? m_host.sessionOutputName() : QString{}, window);
  };
  connect(process, &QProcess::finished, this, [complete](int code, QProcess::ExitStatus status) { complete(code == 0 && status == QProcess::NormalExit); });
  connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) { if (error == QProcess::FailedToStart) complete(false); });
  QTimer::singleShot(1000, process, [process] { process->kill(); });
  process->start("hyprctl", {"-j", "activewindow"});
}

PauseSafety::PlayMode InGameGuide::playMode(const QVariantMap& session, const QVariantMap& metadata) {
  const auto known = PauseSafety::classify(session, metadata);
  const auto lookup = PlayModes::lookupFor(session, metadata);
  // Also asked when IGDB says single player: the store hears about new multiplayer first.
  if (m_enabled && known != PauseSafety::PlayMode::Multiplayer) m_playModes.request(lookup);
  return PauseSafety::combine(known, m_playModes.cached(lookup));
}

void InGameGuide::updatePlayMode() {
  if (m_opened || m_opening || m_session.isEmpty() || WindowSession::isWindowSession(m_session)) return;
  const auto mode = playMode(m_session, m_metadata);
  // Multiplayer sticks for the process, and a snapshot that lost its metadata changes nothing.
  if (mode == m_playMode || mode == PauseSafety::PlayMode::Unknown ||
      m_playMode == PauseSafety::PlayMode::Multiplayer) return;
  m_playMode = mode;
  if (!QSettings("Omakade", "Omakade").contains("guide/pause/" + preferenceKey(m_session)))
    m_pauseWhileOpen = PauseSafety::pausesByDefault(mode, m_session.value("source").toString());
}

void InGameGuide::setSnapshot(const QVariantMap& session, const QVariantMap& metadata,
                              const QString& output, const GameModeWindow& window) {
  if (m_opened || m_opening) return; // Pin the current guide to its original game.
  const bool changedGame = !sameGame(session, m_session);
  auto nextMetadata = metadata;
  if (!changedGame) for (const auto& key : {QString("heroPath"), QString("logoPath")}) {
    const auto cached = m_metadata.value(key).toString();
    if (QUrl(cached).toLocalFile().startsWith(GuideArt::cacheRoot() + '/') &&
        (nextMetadata.value(key).toString().isEmpty() || (key == "heroPath" && GuideArt::needsHero(nextMetadata.value(key).toString()))))
      nextMetadata.insert(key, cached);
  }
  m_session = session; m_metadata = nextMetadata; m_output = output; m_window = window;
  if (changedGame) {
    stopGuard();
    m_onlineNow = false;
    m_playMode = playMode(session, nextMetadata);
    QSettings preferences("Omakade", "Omakade");
    m_pauseWhileOpen = preferences.value("guide/pause/" + preferenceKey(session),
                                         PauseSafety::pausesByDefault(m_playMode, session.value("source").toString())).toBool();
    m_retroArchCombo = RetroArchHome::menuCombo(session.value("pid").toLongLong());
    // A window session has no process to pause: it may be the user's own browser.
    if (WindowSession::isWindowSession(session)) { m_pauseWhileOpen = false; m_retroArchCombo.clear(); }
  } else {
    updatePlayMode(); // Metadata can arrive after the game was first seen.
  }
  cacheAchievements();
  if (m_enabled && changedGame) {
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, session] {
      if (sameGame(session, m_session)) {
        m_metadata = watcher->result();
        m_art.prefetch(session.value("source").toString(), m_metadata);
      }
      watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([session, metadata] { return GuideArt::select(session.value("source").toString(), metadata, GuideArt::cacheRoot()); }));
  }
}

void InGameGuide::setHighlights(const QJsonObject& status) {
  if (status == m_highlights) return;
  m_highlights = status;
  if (m_opened) send({{"type", "update"}, {"payload", payload()}});
}

void InGameGuide::setAsk(const QJsonObject& status) {
  if (status == m_ask) return;
  m_ask = status;
  if (m_opened) send({{"type", "update"}, {"payload", payload()}});
}

bool InGameGuide::hasGame() {
  if (!m_enabled) return false;
  return !m_session.isEmpty();
}

// The running game's achievements for the guide's list: unlocked newest first, then
// locked by how common they are. Counts are queried independently before LIMIT 300 so
// games with >300 achievements report exact unlocked/total counts.
InGameGuide::AchievementSnapshot InGameGuide::achievementSnapshot(const QString& appId,
                                                                  const QString& path) {
  AchievementSnapshot snap;
  if (appId.isEmpty() || path.isEmpty() || !QFileInfo::exists(path)) return snap;
  const auto connection = "omakade-guide-achievements-" + QUuid::createUuid().toString();
  const auto cleanup = qScopeGuard([connection] { QSqlDatabase::removeDatabase(connection); });
  {
    auto database = QSqlDatabase::contains(connection)
                        ? QSqlDatabase::database(connection, false)
                        : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(path);
    database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=200"));
    if (!database.isOpen() && !database.open()) return snap;
    QSqlQuery countQuery(database);
    countQuery.prepare(QStringLiteral(
        "SELECT COUNT(*), COALESCE(SUM(CASE WHEN unlocked != 0 THEN 1 ELSE 0 END), 0) "
        "FROM achievements WHERE app_id = ?"));
    countQuery.addBindValue(appId);
    if (countQuery.exec() && countQuery.next()) {
      snap.total = countQuery.value(0).toInt();
      snap.unlocked = countQuery.value(1).toInt();
    }
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT title, description, icon_url, icon_path, unlocked, unlock_time, rarity, hidden "
                                 "FROM achievements WHERE app_id = ? ORDER BY unlocked DESC, unlock_time DESC, rarity DESC, title LIMIT 300"));
    query.addBindValue(appId);
    if (!query.exec()) return snap;
    while (query.next()) {
      const bool unlocked = query.value(4).toBool();
      const bool hidden = query.value(7).toBool();
      QJsonObject item{{"title", query.value(0).toString()}, {"unlocked", unlocked}, {"hidden", hidden},
                       {"rarity", query.value(6).toDouble()}};
      // Hidden achievements keep their secret until unlocked.
      if (unlocked || !hidden) item.insert("description", query.value(1).toString());
      const auto iconPath = query.value(3).toString();
      const QUrl iconUrl(query.value(2).toString());
      if (!iconPath.isEmpty() && QFileInfo::exists(iconPath)) item.insert("icon", QUrl::fromLocalFile(iconPath).toString());
      else if (acceptsAchievementIconUrl(iconUrl)) item.insert("icon", iconUrl.toString());
      const auto time = query.value(5).toLongLong();
      if (unlocked && time > 0) item.insert("when", QLocale().toString(QDateTime::fromSecsSinceEpoch(time).date(), QStringLiteral("d MMM yyyy")));
      snap.items.append(item);
    }
  }
  return snap;
}

QJsonArray InGameGuide::achievementItems(const QString& appId, const QString& path) {
  return achievementSnapshot(appId, path).items;
}

namespace {
QString nonNullNoteText(const QString& value) {
  return value.isNull() ? QStringLiteral("") : value;
}

bool noteTableHasColumn(QSqlDatabase& db, const QString& table, const QString& column) {
  QSqlQuery q(db);
  if (!q.exec(QStringLiteral("PRAGMA table_info(\"%1\")").arg(table))) return false;
  while (q.next()) {
    if (q.value(1).toString() == column) return true;
  }
  return false;
}

// Standalone emulator profiles (resources/sessiond-profiles.json) whose ROMs live in
// RetroArch's or Ryujinx's library catalog.
QString canonicalCatalogSource(const QString& source) {
  static const QHash<QString, QString> kStandaloneAlias{
      {QStringLiteral("Eden"), QStringLiteral("Ryujinx")},
      {QStringLiteral("mGBA"), QStringLiteral("RetroArch")},
      {QStringLiteral("SameBoy"), QStringLiteral("RetroArch")},
      {QStringLiteral("bsnes"), QStringLiteral("RetroArch")},
      {QStringLiteral("Snes9x"), QStringLiteral("RetroArch")},
      {QStringLiteral("Nestopia"), QStringLiteral("RetroArch")},
      {QStringLiteral("FCEUX"), QStringLiteral("RetroArch")},
      {QStringLiteral("Mednafen"), QStringLiteral("RetroArch")},
      {QStringLiteral("Mupen64Plus"), QStringLiteral("RetroArch")},
      {QStringLiteral("BlastEm"), QStringLiteral("RetroArch")},
      {QStringLiteral("Gens"), QStringLiteral("RetroArch")},
      {QStringLiteral("Flycast"), QStringLiteral("RetroArch")},
      {QStringLiteral("DuckStation"), QStringLiteral("RetroArch")},
      {QStringLiteral("Azahar"), QStringLiteral("RetroArch")},
      {QStringLiteral("xemu"), QStringLiteral("RetroArch")},
  };
  return kStandaloneAlias.value(source, source);
}

struct GenericTableSpec {
  QString table;
  bool hasFlatpakRunner;
  QString pathColumn;
};

const QHash<QString, GenericTableSpec>& genericCatalogTables() {
  static const QHash<QString, GenericTableSpec> kTableForSource{
      {QStringLiteral("RetroArch"), {QStringLiteral("retroarch_games"), false, QStringLiteral("content_path")}},
      {QStringLiteral("Xodus Nexus"), {QStringLiteral("xodus_games"), false, QStringLiteral("install_path")}},
      {QStringLiteral("Dolphin"), {QStringLiteral("dolphin_games"), true, QStringLiteral("path")}},
      {QStringLiteral("Ryujinx"), {QStringLiteral("ryujinx_games"), true, QStringLiteral("path")}},
      {QStringLiteral("shadPS4"), {QStringLiteral("shadps4_games"), true, QStringLiteral("path")}},
      {QStringLiteral("melonDS"), {QStringLiteral("melonds_games"), true, QStringLiteral("path")}},
      {QStringLiteral("PPSSPP"), {QStringLiteral("ppsspp_games"), false, QStringLiteral("path")}},
      {QStringLiteral("Cemu"), {QStringLiteral("cemu_games"), false, QStringLiteral("path")}},
      {QStringLiteral("Xenia"), {QStringLiteral("xenia_games"), false, QStringLiteral("path")}},
      {QStringLiteral("Lichii"), {QStringLiteral("lichii_games"), false, QStringLiteral("path")}},
      {QStringLiteral("Epic Games"), {QStringLiteral("epic_games"), false, {}}},
      {QStringLiteral("Minecraft"), {QStringLiteral("minecraft_games"), false, {}}},
      {QStringLiteral("GeForce NOW"), {QStringLiteral("geforcenow_games"), false, {}}},
      {QStringLiteral("Xbox Cloud Gaming"), {QStringLiteral("xboxcloud_games"), false, {}}},
      {QStringLiteral("Bottles"), {QStringLiteral("bottles_games"), false, {}}},
      {QStringLiteral("Itch.io"), {QStringLiteral("itch_games"), false, {}}},
      {QStringLiteral("ScummVM"), {QStringLiteral("scummvm_games"), false, {}}},
      {QStringLiteral("Game Vibes"), {QStringLiteral("game_vibes_games"), false, {}}},
      {QStringLiteral("Ports"), {QStringLiteral("native_port_games"), false, {}}},
      {QStringLiteral("Kyty"), {QStringLiteral("kyty_games"), false, {}}},
  };
  return kTableForSource;
}

QString catalogTableForSource(const QString& rawSource) {
  const QString source = canonicalCatalogSource(rawSource.trimmed());
  if (source == QLatin1String("Steam")) return QStringLiteral("games");
  if (source == QLatin1String("Heroic") || source == QLatin1String("GOG")) return QStringLiteral("heroic_games");
  if (source == QLatin1String("Lutris")) return QStringLiteral("lutris_games");
  if (source == QLatin1String("Battle.net")) return QStringLiteral("battlenet_games");
  if (source == QLatin1String("Faugus")) return QStringLiteral("faugus_games");
  if (source == QLatin1String("PCSX2")) return QStringLiteral("pcsx2_games");
  if (source == QLatin1String("RPCS3")) return QStringLiteral("rpcs3_games");
  if (source == QLatin1String("Manual")) return QStringLiteral("manual_games");
  const auto& generic = genericCatalogTables();
  const auto it = generic.constFind(source);
  return it != generic.constEnd() ? it.value().table : QString{};
}
} // namespace

InGameGuide::LibraryNoteResolveResult InGameGuide::resolveLibraryNoteIdentity(
    QSqlDatabase& db, const QString& rawSource, const QString& rawRunner, const QString& rawAppId,
    const QString& rawSessionPath, const QString& rawWinePrefix) {
  const QString source = canonicalCatalogSource(nonNullNoteText(rawSource.trimmed()));
  const QString runner = nonNullNoteText(rawRunner.trimmed());
  const QString appId = nonNullNoteText(rawAppId.trimmed());
  const QString path = nonNullNoteText(rawSessionPath.trimmed());
  const QString prefix = nonNullNoteText(rawWinePrefix.trimmed());
  const QString pathCandidate = !path.isEmpty() ? path : appId;
  const QString prefixCandidate = !prefix.isEmpty() ? prefix : pathCandidate;

  const auto found = [](const QString& s, const QString& r, const QString& a) {
    return LibraryNoteResolveResult{LibraryNoteResolveResult::Status::Found,
                                    {nonNullNoteText(s), nonNullNoteText(r), nonNullNoteText(a)}};
  };
  const auto storageErr = []() {
    return LibraryNoteResolveResult{LibraryNoteResolveResult::Status::StorageError, {}};
  };
  const auto notFound = []() {
    return LibraryNoteResolveResult{LibraryNoteResolveResult::Status::NotFound, {}};
  };

  if (source.isEmpty() || (appId.isEmpty() && path.isEmpty() && prefix.isEmpty())) {
    return notFound();
  }

  QSet<QString> tables;
  {
    QSqlQuery tq(db);
    if (!tq.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type='table'"))) {
      return storageErr();
    }
    while (tq.next()) tables.insert(tq.value(0).toString());
  }

  // Runs a single-tier query returning (runner, appId). Returns StorageError on SQL error,
  // Found only when exactly one row matches, NotFound when zero or ambiguous (>1).
  const auto queryUnique = [&](const QString& sql, const QVariantList& binds,
                               const QString& outSource) -> LibraryNoteResolveResult {
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant& b : binds) q.addBindValue(b);
    if (!q.exec()) return storageErr();
    if (!q.next()) return notFound();
    const QString r = nonNullNoteText(q.value(0).toString());
    const QString a = nonNullNoteText(q.value(1).toString());
    if (q.next() || a.isEmpty()) return notFound();
    return found(outSource, r, a);
  };

  // Tiered resolver: Tier 1 exact ID -> Tier 2 unique install/ROM path -> Tier 3 unique prefix.
  if (source == QLatin1String("Steam")) {
    if (!tables.contains(QStringLiteral("games"))) return notFound();
    if (!appId.isEmpty()) {
      const auto res = queryUnique(QStringLiteral("SELECT '', app_id FROM games WHERE app_id = ? LIMIT 2"),
                                   {appId}, source);
      if (res.status != LibraryNoteResolveResult::Status::NotFound) return res;
    }
    return notFound();
  }

  if (source == QLatin1String("Heroic") || source == QLatin1String("GOG")) {
    if (!tables.contains(QStringLiteral("heroic_games"))) return notFound();
    const auto resolveHeroic = [&](const QString& sql, const QVariantList& binds) {
      auto res = queryUnique(sql, binds, source);
      if (res.status == LibraryNoteResolveResult::Status::Found) {
        res.key.source = res.key.runner == QLatin1String("gog-direct")
                             ? QStringLiteral("GOG")
                             : QStringLiteral("Heroic");
      }
      return res;
    };
    // Tier 1: exact (runner, app_id), or unique app_id when runner is absent.
    if (!runner.isEmpty() && !appId.isEmpty()) {
      const auto r1 = resolveHeroic(
          QStringLiteral("SELECT runner, app_id FROM heroic_games WHERE runner = ? AND app_id = ? LIMIT 2"),
          {runner, appId});
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
    } else if (!appId.isEmpty()) {
      const auto r1 = resolveHeroic(
          QStringLiteral("SELECT runner, app_id FROM heroic_games WHERE app_id = ? AND observed_at > 0 LIMIT 2"),
          {appId});
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
    }
    // Tier 2: unique directory match.
    if (!pathCandidate.isEmpty()) {
      const auto r2 = resolveHeroic(
          QStringLiteral("SELECT runner, app_id FROM heroic_games WHERE directory = ? AND observed_at > 0 LIMIT 2"),
          {pathCandidate});
      if (r2.status != LibraryNoteResolveResult::Status::NotFound) return r2;
    }
    // Tier 3: unique Wine prefix fallback.
    if (!prefixCandidate.isEmpty() &&
        noteTableHasColumn(db, QStringLiteral("heroic_games"), QStringLiteral("wine_prefix"))) {
      return resolveHeroic(
          QStringLiteral("SELECT runner, app_id FROM heroic_games WHERE wine_prefix = ? AND observed_at > 0 LIMIT 2"),
          {prefixCandidate});
    }
    return notFound();
  }

  if (source == QLatin1String("Lutris")) {
    if (!tables.contains(QStringLiteral("lutris_games"))) return notFound();
    if (!appId.isEmpty()) {
      const auto r1 = queryUnique(
          QStringLiteral("SELECT '', id FROM lutris_games WHERE id = ? AND observed_at > 0 LIMIT 2"),
          {appId}, source);
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
    }
    if (!pathCandidate.isEmpty()) {
      const auto r2 = queryUnique(
          QStringLiteral("SELECT '', id FROM lutris_games WHERE directory = ? AND observed_at > 0 LIMIT 2"),
          {pathCandidate}, source);
      if (r2.status != LibraryNoteResolveResult::Status::NotFound) return r2;
    }
    if (!prefixCandidate.isEmpty() &&
        noteTableHasColumn(db, QStringLiteral("lutris_games"), QStringLiteral("wine_prefix"))) {
      return queryUnique(
          QStringLiteral("SELECT '', id FROM lutris_games WHERE wine_prefix = ? AND observed_at > 0 LIMIT 2"),
          {prefixCandidate}, source);
    }
    return notFound();
  }

  if (source == QLatin1String("Battle.net")) {
    if (!tables.contains(QStringLiteral("battlenet_games"))) return notFound();
    if (!appId.isEmpty()) {
      const auto r1 = queryUnique(
          QStringLiteral("SELECT COALESCE(runner, ''), game_id FROM battlenet_games "
                         "WHERE game_id = ? AND observed_at > 0 LIMIT 2"),
          {appId}, source);
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
    }
    if (!pathCandidate.isEmpty()) {
      const auto r2 = queryUnique(
          QStringLiteral("SELECT COALESCE(runner, ''), game_id FROM battlenet_games "
                         "WHERE install_path = ? AND observed_at > 0 LIMIT 2"),
          {pathCandidate}, source);
      if (r2.status != LibraryNoteResolveResult::Status::NotFound) return r2;
    }
    if (!prefixCandidate.isEmpty() &&
        noteTableHasColumn(db, QStringLiteral("battlenet_games"), QStringLiteral("wine_prefix"))) {
      return queryUnique(
          QStringLiteral("SELECT COALESCE(runner, ''), game_id FROM battlenet_games "
                         "WHERE wine_prefix = ? AND observed_at > 0 LIMIT 2"),
          {prefixCandidate}, source);
    }
    return notFound();
  }

  if (source == QLatin1String("Faugus")) {
    if (!tables.contains(QStringLiteral("faugus_games"))) return notFound();
    if (!appId.isEmpty()) {
      const auto r1 = queryUnique(
          QStringLiteral("SELECT '', game_id FROM faugus_games WHERE game_id = ? AND observed_at > 0 LIMIT 2"),
          {appId}, source);
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
    }
    if (!pathCandidate.isEmpty()) {
      const auto r2 = queryUnique(
          QStringLiteral("SELECT '', game_id FROM faugus_games WHERE executable_path = ? AND observed_at > 0 LIMIT 2"),
          {pathCandidate}, source);
      if (r2.status != LibraryNoteResolveResult::Status::NotFound) return r2;
    }
    if (!prefixCandidate.isEmpty() &&
        noteTableHasColumn(db, QStringLiteral("faugus_games"), QStringLiteral("wine_prefix"))) {
      return queryUnique(
          QStringLiteral("SELECT '', game_id FROM faugus_games WHERE wine_prefix = ? AND observed_at > 0 LIMIT 2"),
          {prefixCandidate}, source);
    }
    return notFound();
  }

  if (source == QLatin1String("PCSX2")) {
    if (!tables.contains(QStringLiteral("pcsx2_games"))) return notFound();
    const QString discPath =
        appId.startsWith(QStringLiteral("path:")) ? appId.mid(5) : pathCandidate;
    if (!discPath.isEmpty()) {
      const auto r1 = queryUnique(
          QStringLiteral("SELECT COALESCE(serial, ''), 'path:' || path FROM pcsx2_games "
                         "WHERE path = ? AND observed_at > 0 LIMIT 2"),
          {discPath}, source);
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
    }
    if (!appId.isEmpty()) {
      return queryUnique(
          QStringLiteral("SELECT COALESCE(serial, ''), 'path:' || path FROM pcsx2_games "
                         "WHERE game_id = ? AND observed_at > 0 LIMIT 2"),
          {appId}, source);
    }
    return notFound();
  }

  if (source == QLatin1String("RPCS3")) {
    if (!tables.contains(QStringLiteral("rpcs3_games"))) return notFound();
    if (!appId.isEmpty()) {
      const auto r1 = queryUnique(
          QStringLiteral("SELECT '', COALESCE(NULLIF(title_id, ''), game_id) FROM rpcs3_games "
                         "WHERE title_id = ? AND observed_at > 0 LIMIT 2"),
          {appId}, source);
      if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
      const auto r2 = queryUnique(
          QStringLiteral("SELECT '', COALESCE(NULLIF(title_id, ''), game_id) FROM rpcs3_games "
                         "WHERE game_id = ? AND observed_at > 0 LIMIT 2"),
          {appId}, source);
      if (r2.status != LibraryNoteResolveResult::Status::NotFound) return r2;
    }
    if (!pathCandidate.isEmpty()) {
      return queryUnique(
          QStringLiteral("SELECT '', COALESCE(NULLIF(title_id, ''), game_id) FROM rpcs3_games "
                         "WHERE path = ? AND observed_at > 0 LIMIT 2"),
          {pathCandidate}, source);
    }
    return notFound();
  }

  if (source == QLatin1String("Manual")) {
    if (!tables.contains(QStringLiteral("manual_games")) || appId.isEmpty()) return notFound();
    return queryUnique(QStringLiteral("SELECT '', id FROM manual_games WHERE id = ? AND active = 1 LIMIT 2"),
                       {appId}, source);
  }

  const auto& tableForSource = genericCatalogTables();
  const auto it = tableForSource.constFind(source);
  if (it == tableForSource.constEnd() || !tables.contains(it.value().table)) return notFound();
  const auto& spec = it.value();
  const QString runnerExpr =
      spec.hasFlatpakRunner ? QStringLiteral("COALESCE(flatpak_app_id, '')") : QStringLiteral("''");
  // Tier 1: exact game_id match.
  if (!appId.isEmpty()) {
    const auto r1 = queryUnique(
        QStringLiteral("SELECT %1, game_id FROM \"%2\" WHERE game_id = ? AND observed_at > 0 LIMIT 2")
            .arg(runnerExpr, spec.table),
        {appId}, source);
    if (r1.status != LibraryNoteResolveResult::Status::NotFound) return r1;
  }
  // Tier 2: unique ROM / install path match for emulators and Xodus.
  if (!spec.pathColumn.isEmpty() && !pathCandidate.isEmpty() &&
      noteTableHasColumn(db, spec.table, spec.pathColumn)) {
    const auto r2 = queryUnique(
        QStringLiteral("SELECT %1, game_id FROM \"%2\" WHERE \"%3\" = ? AND observed_at > 0 LIMIT 2")
            .arg(runnerExpr, spec.table, spec.pathColumn),
        {pathCandidate}, source);
    if (r2.status != LibraryNoteResolveResult::Status::NotFound) return r2;
  }
  // Dolphin sessions may carry disc_id when launched outside Omakade.
  if (source == QLatin1String("Dolphin") && !appId.isEmpty() &&
      noteTableHasColumn(db, spec.table, QStringLiteral("disc_id"))) {
    const auto r3 = queryUnique(
        QStringLiteral("SELECT %1, game_id FROM \"%2\" WHERE disc_id = ? AND observed_at > 0 LIMIT 2")
            .arg(runnerExpr, spec.table),
        {appId}, source);
    if (r3.status != LibraryNoteResolveResult::Status::NotFound) return r3;
  }
  // LauncherGameModel tables store path/directory inside JSON `record`; match exact path if needed.
  if (spec.pathColumn.isEmpty() && !pathCandidate.isEmpty() &&
      noteTableHasColumn(db, spec.table, QStringLiteral("record"))) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT game_id, record FROM \"%1\" WHERE observed_at > 0")
                    .arg(spec.table))) {
      return storageErr();
    }
    QString matchedId;
    while (q.next()) {
      const QJsonObject rec = QJsonDocument::fromJson(q.value(1).toByteArray()).object();
      const QString recPath = rec.value(QStringLiteral("path")).toString();
      const QString recDir = rec.value(QStringLiteral("directory")).toString();
      if ((!recPath.isEmpty() && recPath == pathCandidate) ||
          (!recDir.isEmpty() && recDir == pathCandidate)) {
        if (!matchedId.isEmpty()) return notFound();
        matchedId = nonNullNoteText(q.value(0).toString());
      }
    }
    if (!matchedId.isEmpty()) return found(source, QStringLiteral(""), matchedId);
  }
  return notFound();
}

QString InGameGuide::gameNoteFor(const QString& source, const QString& runner,
                                 const QString& appId, const QString& path,
                                 const QString& sessionPath, const QString& winePrefix) {
  if (source.isEmpty() || (appId.isEmpty() && sessionPath.isEmpty() && winePrefix.isEmpty()) ||
      path.isEmpty() || !QFileInfo::exists(path)) {
    return {};
  }
  const QString normRunner = nonNullNoteText(runner);
  const auto connection = QStringLiteral("omakade-guide-note-") + QUuid::createUuid().toString();
  const auto cleanup = qScopeGuard([connection] { QSqlDatabase::removeDatabase(connection); });
  {
    auto database = QSqlDatabase::contains(connection)
                        ? QSqlDatabase::database(connection, false)
                        : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(path);
    database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=200"));
    if (!database.isOpen() && !database.open()) return {};

    const auto lookupDirect = [&](const QString& s, const QString& r, const QString& a) -> QString {
      if (s.isEmpty() || a.isEmpty()) return {};
      // Check linked group members primary-first (matching UnifiedGameModel & Save to Notes),
      // falling back to the single installation's row.
      QSqlQuery grp(database);
      grp.prepare(QStringLiteral(
          "SELECT gn.note FROM game_link_members m1 "
          "JOIN game_link_members m2 ON m1.group_id = m2.group_id "
          "JOIN game_notes gn ON gn.source = m2.source AND gn.runner = m2.runner AND gn.app_id = m2.app_id "
          "WHERE m1.source = ? AND m1.runner = ? AND m1.app_id = ? AND gn.note != '' "
          "ORDER BY m2.is_primary DESC, m2.source, m2.runner, m2.app_id LIMIT 1"));
      grp.addBindValue(s);
      grp.addBindValue(r);
      grp.addBindValue(a);
      if (grp.exec() && grp.next()) return grp.value(0).toString();

      QSqlQuery query(database);
      query.prepare(QStringLiteral(
          "SELECT note FROM game_notes WHERE source = ? AND runner = ? AND app_id = ? AND note != '' LIMIT 1"));
      query.addBindValue(s);
      query.addBindValue(r);
      query.addBindValue(a);
      if (query.exec() && query.next()) return query.value(0).toString();
      if (r.isEmpty()) {
        query.prepare(QStringLiteral(
            "SELECT note FROM game_notes WHERE source = ? AND app_id = ? AND note != '' LIMIT 2"));
        query.addBindValue(s);
        query.addBindValue(a);
        if (query.exec() && query.next()) {
          const QString first = query.value(0).toString();
          if (!query.next()) return first;
        }
      }
      return {};
    };

    // Resolve through the same shared tiered resolver Save to Notes uses. Only fall back to the
    // raw key when the source's catalog table does not exist (synthetic note-only test fixtures),
    // so reader and writer strictly agree in production library.sqlite3.
    const auto resolved = resolveLibraryNoteIdentity(database, source, normRunner, appId,
                                                     sessionPath, winePrefix);
    if (resolved.status == LibraryNoteResolveResult::Status::Found) {
      return lookupDirect(resolved.key.source, resolved.key.runner, resolved.key.appId);
    }
    if (resolved.status == LibraryNoteResolveResult::Status::NotFound) {
      const QString catalogTable = catalogTableForSource(source);
      bool hasCatalog = false;
      if (!catalogTable.isEmpty()) {
        QSqlQuery cq(database);
        cq.prepare(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type='table' AND name = ?"));
        cq.addBindValue(catalogTable);
        hasCatalog = cq.exec() && cq.next();
      }
      if (!hasCatalog) return lookupDirect(source, normRunner, appId);
    }
    return {};
  }
}

// Where the running game's achievements are cached: Steam by app ID, RetroAchievements by
// the library's game ID, and Xbox and Epic under the keys their services write.
static QString achievementKey(const QString& source, const QVariantMap& metadata) {
  const auto id = metadata.value("appId").toString();
  if (source == QStringLiteral("Xodus Nexus")) {
    static const QRegularExpression validXodusId(QStringLiteral("^[a-f0-9]{16}$"));
    return validXodusId.match(id).hasMatch() ? QStringLiteral("xodus:") + id : QString{};
  }
  if (source == EpicGames::kSource)
    return EpicGames::validId(id) ? QStringLiteral("epic:") + id : QString{};
  if (source == QStringLiteral("RetroArch")) return id;
  return GuideArt::appId(source, metadata);
}

static QString achievementDatabaseStamp(const QString& path) {
  if (path.isEmpty()) return {};
  const QFileInfo db(path), wal(path + QStringLiteral("-wal"));
  return QStringLiteral("%1:%2:%3:%4")
      .arg(db.lastModified().toMSecsSinceEpoch())
      .arg(db.size())
      .arg(wal.lastModified().toMSecsSinceEpoch())
      .arg(wal.size());
}

void InGameGuide::invalidateAchievements() {
  m_achievementStamp.clear();
  if (!m_session.isEmpty()) cacheAchievements();
}

void InGameGuide::cacheAchievements() {
  const auto id = achievementKey(m_session.value("source").toString(), m_metadata);
  const auto source = m_session.value("source").toString();
  const auto runner = m_metadata.value("runner", m_session.value("runner")).toString();
  const auto noteAppId = m_metadata.value("appId").toString().isEmpty()
                             ? m_session.value("path").toString()
                             : m_metadata.value("appId").toString();
  const auto sessionPath = m_session.value("path").toString();
  const auto winePrefix = m_session.value("winePrefix").toString();
  const auto noteKey = source + QChar::Null + runner + QChar::Null + noteAppId + QChar::Null +
                       sessionPath + QChar::Null + winePrefix;
  const auto stamp = achievementDatabaseStamp(m_achievementDatabase);
  if (id == m_achievementKey && noteKey == m_noteKey && stamp == m_achievementStamp) return;
  const bool gameChanged = id != m_achievementKey || noteKey != m_noteKey;
  m_achievementKey = id;
  m_noteKey = noteKey;
  m_achievementStamp = stamp;
  if (gameChanged) {
    m_achievements = {};
    m_achievementsTotal = 0;
    m_achievementsUnlocked = 0;
    m_note.clear();
  }
  if (id.isEmpty() && noteAppId.isEmpty() && sessionPath.isEmpty() && winePrefix.isEmpty()) return;
  struct GuideDbSnap {
    AchievementSnapshot achievements;
    QString note;
  };
  auto* watcher = new QFutureWatcher<GuideDbSnap>(this);
  connect(watcher, &QFutureWatcher<GuideDbSnap>::finished, this, [this, watcher, id, noteKey] {
    if (id == m_achievementKey && noteKey == m_noteKey) {
      const auto snap = watcher->result();
      m_achievements = snap.achievements.items;
      m_achievementsTotal = snap.achievements.total;
      m_achievementsUnlocked = snap.achievements.unlocked;
      m_note = snap.note;
      if (m_opened) send({{"type", "update"}, {"payload", payload()}});
    }
    watcher->deleteLater();
  });
  watcher->setFuture(
      QtConcurrent::run([id, source, runner, noteAppId, sessionPath, winePrefix, path = m_achievementDatabase] {
        return GuideDbSnap{achievementSnapshot(id, path),
                           gameNoteFor(source, runner, noteAppId, path, sessionPath, winePrefix)};
      }));
}

// The game's window: by its process, or for Steam games by the steam_app_<id> class.
GameModeWindow InGameGuide::gameWindow(const QVariantMap& session) const {
  if (sameGame(session, m_session)) return m_window;
  return {};
}

QJsonObject InGameGuide::payload(bool includeFull) const {
  auto data = GuidePayload::build(m_session, m_metadata, m_output, m_family, m_pauseWhileOpen && !m_onlineNow, m_paused, {}, false);
  auto model = data.value("data").toObject();
  if (!m_session.isEmpty()) {
    auto game = model.value("game").toObject();
    game.insert("forceReady", m_forceReady);
    if (m_window.valid()) game.insert("windowAddress", m_window.address);
    if (const qint64 pid = m_session.value("pid").toLongLong(); pid > 0) {
      game.insert("pid", pid);
      game.insert("procStart", m_session.value("procStart").toLongLong());
      const qint64 winPid = m_session.value("windowPid", pid).toLongLong();
      if (winPid > 0) game.insert("windowPid", winPid);
    }
    // How to reach RetroArch's own menu now that Home opens the guide.
    if (!m_retroArchCombo.isEmpty()) game.insert("retroarchMenu", m_retroArchCombo);
    // Keep personal notes and large achievement lists off the CLI summon argv (avoiding E2BIG
    // and /proc/cmdline exposure); deliver them immediately over the authenticated Unix socket.
    if (includeFull && !m_note.isEmpty()) game.insert("note", m_note);
    const auto items = m_achievements;
    if (!items.isEmpty() || m_achievementsTotal > 0) {
      auto achievements = game.value("achievements").toObject();
      int unlocked = 0;
      for (const auto& item : items) unlocked += item.toObject().value("unlocked").toBool() ? 1 : 0;
      const int total = m_achievementsTotal > 0 ? m_achievementsTotal : int(items.size());
      const int unlockedCount = m_achievementsTotal > 0 ? m_achievementsUnlocked : unlocked;
      achievements.insert("total", achievements.value("total").toInt(total));
      achievements.insert("unlocked", achievements.value("unlocked").toInt(unlockedCount));
      achievements.insert("truncated", total > int(items.size()));
      if (includeFull) achievements.insert("items", items);
      game.insert("achievements", achievements);
    }
    game.insert("onlineNow", m_onlineNow);
    model.insert("game", game);
    const auto stats = GuideActions::performance(m_session.value("performanceSource").toMap());
    if (!stats.isEmpty()) model.insert("performance", stats);
  }
  if (!m_session.isEmpty() && !m_highlights.isEmpty()) model.insert("highlights", m_highlights);
  if (!m_session.isEmpty() && !WindowSession::isWindowSession(m_session) &&
      m_session.value(QStringLiteral("pid")).toLongLong() > 0 && !m_ask.isEmpty()) {
    QJsonObject askPayload = m_ask;
    if (!includeFull) {
      askPayload.remove("text");
      askPayload.remove("turns");
      askPayload.remove("pendingQuestion");
    }
    model.insert("ask", askPayload);
  }
  // Desktop is Game Mode's park; a game outside Game Mode or parked is already on the desktop.
  model.insert("desktop", !m_session.isEmpty() && m_context.value("gameModeActive").toBool() &&
                              !m_context.value("gameModeParked").toBool());
  const auto scale = m_context.value("scale").toDouble(1);
  data.insert("scale", scale); // Explicit 1 also clears an earlier couch open.
  data.insert("data", model);
  data.insert("backend", QJsonObject{{"socket", m_socketPath}, {"token", m_token}});
  return data;
}

bool InGameGuide::setPaused(bool paused, bool unlessOnline) {
  if (!paused) { stopGuard(); return true; }
  if (m_paused || m_guard) return true;
  // Never pause a window session: its process may be the user's whole browser.
  if (WindowSession::isWindowSession(m_session)) return false;
  const auto pid = m_session.value("pid").toLongLong(), start = m_session.value("procStart").toLongLong();
  if (start <= 0 || !ProcFs::processAlive(pid, start)) return false;
  // Wait for any previous stopping guard to finish its exit SIGCONT before starting a new guard.
  m_pauseUnlessOnline = unlessOnline;
  if (m_stoppingGuard && m_stoppingGuard->state() != QProcess::NotRunning) {
    m_pendingPause = true;
    return true;
  }
  m_pendingPause = false;
  auto* guard = new QProcess(this); m_guard = guard; m_guardPins = {};
  m_anrToken = QUuid::createUuid().toString(QUuid::Id128);
  guard->setProcessEnvironment(m_environment);
  // Steam's networking library leaves idle sockets in most Steam games.
  const bool ignoreIdle = m_playMode == PauseSafety::PlayMode::SinglePlayer &&
                          m_session.value("source").toString() == QLatin1String("Steam");
  // Nothing says this game is played alone, and nobody asked for the pause.
  const bool anyConnection = m_playMode == PauseSafety::PlayMode::Unknown &&
                             !QSettings("Omakade", "Omakade").contains("guide/pause/" + preferenceKey(m_session));
  auto pending = std::make_shared<QByteArray>();
  const auto failed = [this, guard] {
    if (m_guard != guard) return;
    const bool notifyFailure = m_persistPauseOnSuccess;
    stopGuard(); m_pauseWhileOpen = false;
    qWarning("Guide: pause unavailable; the game remains running.");
    if (m_opened) {
      send({{"type", "update"}, {"payload", payload()}});
      if (notifyFailure) toast("Could not pause this game", "It stays running while the guide is open");
    }
  };
  connect(guard, &QProcess::started, this, [this, guard, pid, start, unlessOnline, ignoreIdle, anyConnection, token = m_anrToken] {
    if (m_guard != guard) { guard->closeWriteChannel(); return; }
    guard->write(QJsonDocument(QJsonObject{{"action", "pause"}, {"pid", pid}, {"start", start}, {"recoverable", true},
                                           {"unlessOnline", unlessOnline}, {"ignoreIdle", ignoreIdle},
                                           {"anyConnection", anyConnection}, {"anrToken", token}}).toJson(QJsonDocument::Compact) + '\n');
  });
  connect(guard, &QProcess::readyReadStandardOutput, this, [this, guard, pending, failed] {
    pending->append(guard->readAllStandardOutput());
    while (pending->contains('\n')) {
      const int end = pending->indexOf('\n');
      const auto reply = QJsonDocument::fromJson(pending->left(end)).object(); pending->remove(0, end + 1);
      if (m_guard != guard) continue;
      if (reply.contains("pin")) {
        m_guardPins.append(reply.value("pin"));
        if (!m_resumeTree.adopt(m_guardPins)) { failed(); return; }
        guard->write("pin-ok\n");
      } else if (reply.contains("ok")) {
        if (reply.value("online").toBool()) {
          // Nothing was stopped. The game keeps its connection, and its preference stands for
          // the next time it is played alone.
          stopGuard(); m_onlineNow = true;
          qInfo("Guide: the game is connected online and keeps running.");
          if (m_opened) send({{"type", "update"}, {"payload", payload()}});
          return;
        }
        if (!reply.value("ok").toBool()) { failed(); return; }
        m_paused = true;
        if (std::exchange(m_persistPauseOnSuccess, false) && !m_session.isEmpty()) {
          QSettings preferences("Omakade", "Omakade");
          preferences.setValue("guide/pause/" + preferenceKey(m_session), true);
          preferences.sync();
        }
        qInfo("Guide timing: paused elapsed_ms=%lld", m_summonClock.isValid() ? m_summonClock.elapsed() : 0);
        if (m_opened) send({{"type", "update"}, {"payload", payload()}});
      }
    }
  });
  connect(guard, &QProcess::finished, this, [this, guard, failed] {
    if (m_guard == guard) { const bool wasPaused = m_paused; failed(); if (wasPaused) finishClose(true); }
    guard->deleteLater();
  });
  connect(guard, &QProcess::errorOccurred, this, [failed, guard](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) { failed(); guard->deleteLater(); }
  });
  QTimer::singleShot(2500, guard, [this, guard, failed] { if (m_guard == guard && !m_paused) failed(); });
  guard->start(executable("omakade-guide-guard"));
  return true; // Accepted; the payload changes only after the safe asynchronous handshake.
}

void InGameGuide::stopGuard() {
  m_paused = false;
  m_pendingPause = false;
  m_persistPauseOnSuccess = false;
  m_resumeTree.signal(SIGCONT); m_resumeTree.clear(); m_guardPins = {};
  auto* guard = m_guard.data(); m_guard = nullptr;
  const auto token = std::exchange(m_anrToken, {});
  const auto release = [token, environment = m_environment] {
    if (!token.isEmpty()) (void)QtConcurrent::run([token, environment] { GuideAnr::release(token, environment); });
  };
  // The fallback must follow guard exit. Releasing while it can still acquire
  // leaves a token behind if the shutdown deadline kills the guard afterwards.
  if (guard && guard->state() != QProcess::NotRunning) {
    m_stoppingGuard = guard;
    connect(guard, &QProcess::finished, this, [this, guard, release] {
      release();
      if (m_stoppingGuard == guard) m_stoppingGuard = nullptr;
      if (m_pendingPause && (m_opened || m_opening) && m_pauseWhileOpen && !m_session.isEmpty()) {
        m_pendingPause = false;
        if (!setPaused(true, m_pauseUnlessOnline)) {
          m_pauseWhileOpen = false;
          m_persistPauseOnSuccess = false;
          if (m_opened) {
            send({{"type", "update"}, {"payload", payload()}});
            toast("Could not pause this game", "It stays running while the guide is open");
          }
        }
      }
    });
  } else release();
  if (!guard) return;
  // EOF cancels pending pin handshakes and resumes any processes the guard owns.
  guard->closeWriteChannel();
  QTimer::singleShot(2000, guard, [guard] { if (guard->state() != QProcess::NotRunning) guard->terminate(); });
  QTimer::singleShot(3000, guard, [guard] { if (guard->state() != QProcess::NotRunning) guard->kill(); });
}

bool InGameGuide::toggle(const QString& node, bool fallback) {
  if (!m_enabled) return false;
  if (m_opened || m_opening) { close(); return true; }
  updatePlayMode(); // A store can have answered while the guide was last open.
  m_summonClock.start();
  qInfo("Guide timing: request mono_ns=%lld", qint64(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));
  m_restoreFocus = true;
  m_token = QUuid::createUuid().toString(QUuid::WithoutBraces);
  m_family = node.isEmpty() ? "keyboard" : "generic";
  QString pad, error;
  m_forceReady = false; m_quitTree.clear(); m_quitSession.clear();
  m_input.grab(node, &pad, &error);
  m_grabWarning = error;
  if (!node.isEmpty()) m_family = pad;
  m_opening = true;
  m_onlineNow = false;
  if (!m_session.isEmpty() && m_pauseWhileOpen && !setPaused(true, true)) {
    m_pauseWhileOpen = false;
    qWarning("Guide: pause unavailable; the game remains running.");
  }
  m_poll.start();
  const auto token = m_token;
  QTimer::singleShot(3000, this, [this, token] { if (token == m_token && m_opening) finishClose(true); });
  qInfo("Guide timing: summon dispatched elapsed_ms=%lld", m_summonClock.elapsed());
  shell({"shell", "summon", "omakade.guide", QString::fromUtf8(QJsonDocument(m_lastPayload = payload(false)).toJson(QJsonDocument::Compact))},
        [this, token, fallback](bool ok, const QByteArray& reply) {
          if (token != m_token) return;
          if (!ok || reply.trimmed() == "unknown" || reply.trimmed() == "false" || reply.trimmed() == "error") {
            const bool shown = m_opened;
            finishClose(true);
            if (!shown && fallback) emit summonFailed();
          }
        });
  return true;
}

void InGameGuide::setContext(const QJsonObject& context) {
  m_context = context;
  // Once parked, coming back by any route ends it: a later park is not the guide's.
  if (context.value("gameModeParked").toBool()) m_returnParked = !m_returnTo.isEmpty();
  else if (m_returnParked && context.contains("gameModeParked")) { m_returnTo = {}; m_returnParked = false; }
}

void InGameGuide::reopen(const QString& node) {
  if (showing() || !hasGame() || !usable()) return;
  const auto address = gameWindow(m_session).address;
  if (!HyprlandEval::validAddress(address)) return;
  // The library is mapped again and takes focus some time after the resume. Keep putting the
  // game in front, the way closing the guide does, until Hyprland reports it active and it
  // stays there; only then open the guide over it.
  auto* watcher = new QFutureWatcher<int>(this);
  connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher, node] {
    const int elapsed = watcher->result(); watcher->deleteLater();
    if (elapsed < 0) qWarning("Guide: the game did not stay in front of the library");
    else qInfo("Guide: game in front after %d ms", elapsed);
    if (!showing() && hasGame()) toggle(node, false);
  });
  watcher->setFuture(QtConcurrent::run([address = address, pid = m_session.value("pid").toLongLong(), environment = m_environment]() mutable {
    const auto hyprctl = [&environment](const QStringList& arguments) {
      QProcess process; process.setProcessEnvironment(environment); process.start("hyprctl", arguments);
      if (!process.waitForFinished(1000)) { process.kill(); process.waitForFinished(); return QByteArray(); }
      return process.readAllStandardOutput();
    };
    // A game with a second window (a launcher, an emulator's dialog) keeps its fullscreen
    // one in front: focusing the other would take fullscreen away from the game.
    for (const auto& value : QJsonDocument::fromJson(hyprctl({"-j", "clients"})).array()) {
      const auto client = value.toObject();
      if (pid > 0 && client.value("pid").toInteger() == pid && client.value("fullscreen").toInt() != 0 &&
          HyprlandEval::validAddress(client.value("address").toString())) {
        address = client.value("address").toString(); break;
      }
    }
    QElapsedTimer clock; clock.start();
    for (int stable = 0; clock.elapsed() < 3000; QThread::msleep(100)) {
      if (QJsonDocument::fromJson(hyprctl({"-j", "activewindow"})).object().value("address").toString() == address) {
        if (++stable >= 3) return int(clock.elapsed());
        continue;
      }
      stable = 0;
      hyprctl({"eval", "hl.dispatch(hl.dsp.focus({window=" + HyprlandEval::luaString("address:" + address) + "}))"});
    }
    return -1;
  }));
}

bool InGameGuide::returnPending() const {
  return !m_returnTo.isEmpty() && m_context.value("gameModeParked").toBool() && sessionLive(m_returnTo);
}

void InGameGuide::restoreWindow(std::function<void(bool)> done) {
  const auto game = m_session;
  const auto window = m_window;
  auto* watcher = new QFutureWatcher<bool>(this);
  connect(watcher, &QFutureWatcher<bool>::finished, this, [watcher, done] { const bool ok = watcher->result(); watcher->deleteLater(); done(ok); });
  watcher->setFuture(QtConcurrent::run([game, window, environment = m_environment] {
    const bool windowSession = WindowSession::isWindowSession(game);
    if (!window.valid() || !sessionLive(game)) return false;
    QProcess query; query.setProcessEnvironment(environment); query.start("hyprctl", {"-j", "clients"});
    if (!query.waitForFinished(1000)) { query.kill(); query.waitForFinished(); return false; }
    bool matches = false;
    const auto clients = QJsonDocument::fromJson(query.readAllStandardOutput()).array();
    if (windowSession) {
      matches = WindowSession::find(clients, game.value("source").toString(), window.address)
                    .value("address").toString() == window.address;
    } else for (const auto& value : clients) {
      const auto client = value.toObject();
      const qint64 clientPid = client.value("pid").toInteger();
      const qint64 gamePid = game.value("pid").toLongLong();
      const qint64 windowPid = game.value("windowPid", gamePid).toLongLong();
      if ((clientPid == gamePid || (windowPid > 0 && clientPid == windowPid)) &&
          client.value("address").toString() == window.address)
        matches = true;
    }
    if (!matches || !HyprlandEval::validAddress(window.address)) return false;
    QProcess focus; focus.setProcessEnvironment(environment);
    focus.start("hyprctl", {"eval", "hl.dispatch(hl.dsp.focus({window=" + HyprlandEval::luaString("address:" + window.address) + "}))"});
    if (!focus.waitForFinished(1000)) { focus.kill(); focus.waitForFinished(); return false; }
    return focus.exitStatus() == QProcess::NormalExit && focus.exitCode() == 0 && focus.readAllStandardOutput().trimmed() == "ok";
  }));
}

void InGameGuide::close() { finishClose(true); }

void InGameGuide::finishClose(bool hide) {
  const bool hadGuide = m_opened || m_opening;
  QElapsedTimer closeClock; closeClock.start();
  m_opened = m_opening = false;
  m_token.clear();
  m_poll.stop();
  m_polling = false;
  m_commands.clear();
  m_input.release();
  stopGuard();
  m_lastPayload = {};
  emit changed();
  if (hadGuide) qInfo("Guide timing: closed elapsed_ms=%lld", closeClock.elapsed());
  if (hide && hadGuide) shell({"shell", "hide", "omakade.guide"});
  if (m_chordHintPending && hadGuide && m_restoreFocus && !m_session.isEmpty()) notifySteamChords();
  m_chordHintPending = false;
  if (hadGuide && m_restoreFocus && !m_session.isEmpty()) {
    const auto game = m_session;
    QTimer::singleShot(100, this, [this, game] {
      if (m_opened || m_opening || (m_host.gameModeParked && m_host.gameModeParked()) || !sessionLive(game)) return;
      const auto window = gameWindow(game);
      if (window.valid()) {
        if (m_host.focusWindow) m_host.focusWindow(window.address);
        else restoreWindow([](bool) {});
      }
    });
  }
}

void InGameGuide::message(const QJsonObject& data) {
  const auto action = data.value("action").toString();
  if (action == "input-ack" && m_injectedInput) {
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    qInfo().noquote() << "GUIDE_LATENCY_MS" << (now - data.value("value").toObject().value("receivedNs").toString().toLongLong()) / 1000000.0;
  }
  if (action == "opened" && m_opening) { qInfo("Guide timing: opened elapsed_ms=%lld", m_summonClock.isValid() ? m_summonClock.elapsed() : 0); m_opening = false; m_opened = true; emit changed(); send({{"type", "update"}, {"payload", payload()}}); }
  if (action == "opened" && !m_grabWarning.isEmpty()) toast(m_grabWarning);
  else if (action == "opened" && m_opened) hintSteamChords();
  else if (action == "input-family" && m_opened && data.value("value") == "keyboard") m_family = "keyboard";
  else if (action == "closed" || action == "surface-failed") finishClose(false);
  else if (action == "inject" && m_injectedInput && m_opened) {
    const auto event = data.value("value").toObject();
    if (m_testPadWriter >= 0) {
      input_event raw{};
      raw.type = event.value("type").toInt(); raw.code = event.value("code").toInt(); raw.value = event.value("value").toInt();
      ::write(m_testPadWriter, &raw, sizeof(raw));
      if (raw.type != EV_SYN) { input_event syn{}; syn.type = EV_SYN; syn.code = SYN_REPORT; ::write(m_testPadWriter, &syn, sizeof(syn)); }
    } else {
      m_input.inject(event.value("type").toInt(), event.value("code").toInt(), event.value("value").toInt());
      if (event.value("type").toInt() != EV_SYN) m_input.inject(EV_SYN, SYN_REPORT, 0);
    }
  } else if (action == "save-highlight" && m_opened && !m_session.isEmpty() && !m_highlights.isEmpty()) {
    emit highlightRequested(summonElapsedMs());
  } else if (action == "screenshot-saved" && !m_session.isEmpty()) {
    const QString path = data.value("value").toObject().value("path").toString();
    if (!path.isEmpty()) emit screenshotSaved(path, m_session, m_metadata);
  } else if (action == "ask") {
    const auto request = data.value("value").toObject();
    const QString mode = request.value("mode").toString();
    const QString image = request.value("image").toString();
    const QString question = request.value("question").toString();
    const auto dropLateImage = [&] {
      if (image.isEmpty()) return;
      const QString shotsRoot = m_ask.value("shots").toString();
      if (shotsRoot.isEmpty()) return;
      const QFileInfo shotsInfo(shotsRoot);
      if (shotsInfo.fileName() != QStringLiteral("shots")) return;
      AskService::removeSafeShotFile(shotsInfo.absolutePath(), image);
    };
    bool ownershipValid = m_opened && !m_session.isEmpty() && !m_ask.isEmpty() &&
                          (mode == QStringLiteral("next") || mode == QStringLiteral("followup") ||
                           mode == QStringLiteral("lookup"));
    if (ownershipValid && mode == QStringLiteral("next")) {
      const qint64 reqPid = request.value("pid").toInteger(0);
      const qint64 reqStart = request.value("procStart").toInteger(-1);
      const QString reqAddr = request.value("windowAddress").toString();
      const qint64 curPid = m_session.value("pid").toLongLong();
      const qint64 curStart = m_session.value("procStart").toLongLong();
      if (reqPid <= 0 || reqPid != curPid || reqStart != curStart || !m_window.valid() ||
          reqAddr.isEmpty() || reqAddr != m_window.address) {
        ownershipValid = false;
      }
    }
    if (ownershipValid) {
      if (mode != QStringLiteral("next")) {
        dropLateImage();
        emit askRequested(mode, {}, question);
      } else {
        emit askRequested(mode, image, question);
      }
    } else {
      dropLateImage();
    }
  } else if (action == "ask-clear" && m_opened && !m_session.isEmpty() && !m_ask.isEmpty()) {
    emit askClearRequested();
  } else if (action == "ask-save-note" && m_opened && !m_session.isEmpty() && !m_ask.isEmpty()) {
    const QString text = data.value("value").toObject().value("text").toString().trimmed();
    QString chosen = text;
    if (chosen.isEmpty() && m_ask.value("state").toString() == QStringLiteral("answer")) {
      chosen = m_ask.value("text").toString().trimmed();
    }
    if (chosen.isEmpty()) {
      const auto turns = m_ask.value("turns").toArray();
      for (qsizetype i = turns.size() - 1; i >= 0; --i) {
        const auto turn = turns.at(i).toObject();
        if (turn.value("role").toString() == QStringLiteral("assistant")) {
          chosen = turn.value("text").toString().trimmed();
          if (!chosen.isEmpty()) break;
        }
      }
    }
    if (!chosen.isEmpty()) emit askSaveNoteRequested(chosen, m_session, m_metadata);
  } else if (action == "toggle-pause" && m_opened && !m_session.isEmpty() &&
             !WindowSession::isWindowSession(m_session)) {
    const bool wantPause = data.value("value").toBool();
    m_onlineNow = false; // The user's choice, made knowing the game is online.
    if (wantPause) {
      m_pauseWhileOpen = true;
      m_persistPauseOnSuccess = true;
      if (!setPaused(true)) {
        m_pauseWhileOpen = false;
        m_persistPauseOnSuccess = false;
        toast("Could not pause this game", "It stays running while the guide is open");
      }
    } else {
      m_pauseWhileOpen = false;
      QSettings preferences("Omakade", "Omakade");
      preferences.setValue("guide/pause/" + preferenceKey(m_session), false);
      preferences.sync();
      stopGuard();
    }
    send({{"type", "update"}, {"payload", payload()}});
  } else if (action == "desktop" && m_opened && !m_session.isEmpty() &&
             m_context.value("gameModeActive").toBool()) {
    // Leave the way holding Home does: close the guide, resume the game and let go of
    // the pads first, then park a running game exactly as Home did in 1.15.
    m_restoreFocus = false;
    m_returnTo = m_session; m_returnParked = false;
    finishClose(true);
    emit desktopRequested();
  } else if ((action == "quit-confirmed" || action == "force-quit") && m_opened) {
    stopGuard();
    // Unverified title-matched identities must never authorize process signaling.
    if (m_session.value("fromWindowTitle").toBool() || m_quitSession.value("fromWindowTitle").toBool()) {
      toast("Quit this game from its own menu");
      return;
    }
    // A game shown in a window that may be the user's browser: closing its window is the
    // only way it ends, for force quit too.
    if (WindowSession::isWindowSession(m_session) || WindowSession::isWindowSession(m_quitSession)) {
      quitWindow(action == "force-quit");
      return;
    }
    if (action == "force-quit") {
      if (!m_forceReady) return;
      if (ProcFs::processAlive(m_quitSession.value("pid").toLongLong(), m_quitSession.value("procStart").toLongLong()))
        m_quitTree.pin(m_quitSession.value("pid").toLongLong(), m_quitSession.value("procStart").toLongLong());
      const auto pid = m_quitSession.value("pid").toLongLong();
      const bool stopped = m_sessions && m_sessions->forceStopSession(pid, m_quitSession.value("procStart").toLongLong());
      m_quitTree.signal(SIGKILL, stopped ? pid : -1); close(); return;
    }
    if (!m_quitTree.pin(m_session.value("pid").toLongLong(), m_session.value("procStart").toLongLong())) { toast("Game is no longer running"); return; }
    m_quitSession = m_session;
    const auto pid = m_quitSession.value("pid").toLongLong();
    const bool stopped = m_sessions && m_sessions->stopSession(pid, m_quitSession.value("procStart").toLongLong());
    m_quitTree.signalGame(SIGTERM, stopped ? pid : -1);
    const auto token = m_token;
    // Close as soon as the game is gone; after five seconds offer force quit instead.
    auto waited = std::make_shared<int>(0);
    auto check = std::make_shared<std::function<void()>>();
    *check = [this, token, waited, check] {
      if (token != m_token) return;
      if (!m_quitTree.alive()) { close(); return; }
      if (++*waited < 25) { QTimer::singleShot(m_quitPollMs, this, *check); return; }
      m_forceReady = true;
      send({{"type", "update"}, {"payload", payload()}});
      toast("Game is still running", "Force quit is now available");
    };
    QTimer::singleShot(m_quitPollMs, this, *check);
  }
}

void InGameGuide::quitWindow(bool force) {
  if (force && !m_forceReady) return;
  if (!force) m_quitSession = m_session;
  const auto session = m_quitSession;
  const auto token = m_token;
  auto* watcher = new QFutureWatcher<WindowSession::CloseResult>(this);
  connect(watcher, &QFutureWatcher<WindowSession::CloseResult>::finished, this, [this, watcher, token] {
    const auto result = watcher->result();
    watcher->deleteLater();
    if (token != m_token) return;
    if (result == WindowSession::CloseResult::Closed || result == WindowSession::CloseResult::NotFound) {
      close();
      return;
    }
    // Force quit closes the window again; it never signals anything.
    m_forceReady = true;
    send({{"type", "update"}, {"payload", payload()}});
    toast("Game is still running", "Force quit asks its window to close again");
  });
  watcher->setFuture(QtConcurrent::run([session, environment = m_environment, wait = m_quitPollMs * 25] {
    return WindowSession::close(session.value("address").toString(), session.value("source").toString(), wait,
                                environment);
  }));
}

void InGameGuide::send(const QJsonObject& data) {
  if (!m_peer || m_peer->state() != QLocalSocket::ConnectedState) return;
  auto outgoing = data;
  if (data.value("type") == "update") {
    const auto current = data.value("payload").toObject();
    const auto changes = GuidePayload::difference(m_lastPayload, current);
    if (changes.isEmpty()) return;
    auto patch = current;
    patch.insert("delta", true);
    patch.insert("data", changes.value("data").toObject());
    outgoing.insert("payload", patch);
    m_lastPayload = current;
  }
  m_peer->write(QJsonDocument(outgoing).toJson(QJsonDocument::Compact) + '\n');
  m_peer->flush();
}

bool InGameGuide::steamGuideChords(const QStringList& steamRoots) {
  for (const auto& root : steamRoots) {
    ValveKeyValues login;
    if (!ValveKeyValuesParser::parseFile(root + "/config/loginusers.vdf", &login)) continue;
    const auto* users = login.object("users");
    if (!users) continue;
    QStringList accounts, recent;
    QString latest; qint64 latestTime = -1;
    for (auto it = users->objects.cbegin(); it != users->objects.cend(); ++it) {
      bool numeric = false;
      const auto id = it.key().toULongLong(&numeric);
      if (!numeric || !(id & 0xffffffffULL)) continue;
      const auto account = QString::number(id & 0xffffffffULL);
      accounts.append(account);
      if (it.value().value("MostRecent") == "1") recent.append(account);
      bool stamped = false;
      const auto time = it.value().value("Timestamp").toLongLong(&stamped);
      if (stamped && time > latestTime) { latestTime = time; latest = account; }
    }
    // Newer Steam leaves MostRecent out; the account signed in last has the newest timestamp.
    if (recent.isEmpty() && !latest.isEmpty()) recent.append(latest);
    for (const auto& account : recent.isEmpty() ? accounts : recent) {
      ValveKeyValues local;
      if (!ValveKeyValuesParser::parseFile(root + "/userdata/" + account + "/config/localconfig.vdf", &local)) continue;
      const auto* store = local.object("UserLocalConfigStore");
      // Steam writes the setting only once it is changed; it starts on.
      if (store && store->value("SteamController_Enable_Chord") != "0") return true;
    }
  }
  return false;
}

static QString chordHintKey(const QVariantMap& session) {
  return session.value("pid").toString() + ':' + session.value("procStart").toString();
}

void InGameGuide::hintSteamChords() {
  // Only a controller's Home reaches Steam, and only a game Steam runs has its overlay.
  if (m_family == "keyboard" || m_session.value("source").toString() != "Steam") return;
  // A game counts as told only once the notice is sent, so a guide left another way asks again.
  if (chordHintKey(m_session) == m_chordHintGame) return;
  auto* watcher = new QFutureWatcher<bool>(this);
  connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher] {
    const bool on = watcher->result(); watcher->deleteLater();
    ++m_chordReads;
    if (!on) return;
    // Notifications show under the guide, so it is said on resume, next to Steam's overlay.
    if (showing()) m_chordHintPending = true;
    else notifySteamChords();
  });
  watcher->setFuture(QtConcurrent::run([roots = m_steamRoots] {
    return steamGuideChords(roots.isEmpty() ? discoverSteamRoots() : roots);
  }));
}

void InGameGuide::notifySteamChords() {
  m_chordHintPending = false;
  m_chordHintGame = chordHintKey(m_session);
  const auto sender = QStandardPaths::findExecutable("omarchy-notification-send");
  if (sender.isEmpty()) return;
  QProcess::startDetached(sender, {"Steam also opens its overlay on Home",
      "Turn off Enable Guide Button Chords in Steam's Settings > Controller > Show Advanced Settings."});
}

void InGameGuide::toast(const QString& title, const QString& detail) {
  send({{"type", "toast"}, {"title", title}, {"detail", detail}});
}

void InGameGuide::poll() {
  if (m_polling || (!m_opened && !m_opening)) return;
  m_polling = true;
  const auto token = m_token;
  shell({"shell", "call", "omakade.guide", "state", ""}, [this, token](bool ok, const QByteArray& reply) {
    m_polling = false;
    if (token != m_token) return;
    const auto state = QJsonDocument::fromJson(reply).object();
    if (!ok || state.value("token").toString() != token ||
        (!state.value("opened").toBool() && !state.value("opening").toBool())) {
      finishClose(true);
      return;
    }
    if (!m_session.isEmpty() && m_quitSession.isEmpty() && !sessionLive(m_session)) {
      stopGuard(); m_session.clear(); m_metadata.clear(); m_window = {}; m_achievements = {};
      m_achievementsTotal = 0; m_achievementsUnlocked = 0; m_note.clear(); m_noteKey.clear();
      emit gameExited();
    } else if (!m_session.isEmpty()) {
      cacheAchievements();
    }
    send({{"type", "update"}, {"payload", payload()}});
  });
}

void InGameGuide::shell(const QStringList& arguments, std::function<void(bool, QByteArray)> done) {
  m_commands.enqueue({arguments, std::move(done)});
  runShellCommand();
}

void InGameGuide::runShellCommand() {
  if (m_shellRunning || m_commands.isEmpty()) return;
  m_shellRunning = true;
  const auto command = m_commands.dequeue();
  auto* process = new QProcess(this);
  auto completed = std::make_shared<bool>(false);
  const auto finish = [this, process, command, completed](bool ok) {
    if (*completed) return;
    *completed = true;
    if (command.done) command.done(ok, process->readAllStandardOutput());
    process->deleteLater();
    m_shellRunning = false;
    QTimer::singleShot(0, this, &InGameGuide::runShellCommand);
  };
  connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
    finish(status == QProcess::NormalExit && code == 0);
  });
  connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) finish(false);
  });
  QTimer::singleShot(2500, process, [process] { process->kill(); });
  process->setProcessEnvironment(m_environment);
  process->start("omarchy-shell", command.arguments);
}
