#include "tracking/AppNotify.h"
#include "guide/ResidentGuide.h"
#include "highlights/ReplayBuffer.h"
#include "saves/SaveSync.h"
#include <QFutureWatcher>
#include <QProcess>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include "tracking/AttributionAdapter.h"
#include "tracking/DiscordPresence.h"
#include "tracking/HyprlandEval.h"
#include "tracking/HyprlandWindows.h"
#include "tracking/LauncherInstalls.h"
#include "tracking/LiveSessions.h"
#include "tracking/ProcFs.h"
#include "tracking/PrivateStorage.h"
#include "tracking/ProcessMatcher.h"
#include "tracking/SessionDatabase.h"
#include "tracking/SessionRecorder.h"
#include "tracking/SessionTitleIndex.h"
#include "tracking/EpicGames.h"
#include "tracking/SteamInstalls.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>
#include <csignal>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <unistd.h>
#include <vector>

namespace {
int g_signalPipe[2] = {-1, -1};

void handleTerminationSignal(int) {
  const char byte = 1;
  if (g_signalPipe[1] >= 0) {
    const auto ignored = ::write(g_signalPipe[1], &byte, 1);
    (void)ignored;
  }
}

void installTerminationHandlers(QCoreApplication& app) {
  if (::pipe2(g_signalPipe, O_NONBLOCK | O_CLOEXEC) != 0) return;
  auto* notifier = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, &app);
  QObject::connect(notifier, &QSocketNotifier::activated, &app, [&app, notifier] {
    notifier->setEnabled(false);
    char buf[32];
    while (::read(g_signalPipe[0], buf, sizeof(buf)) > 0) {}
    app.quit();
  });
  QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [] {
    ::signal(SIGTERM, SIG_DFL);
    ::signal(SIGINT, SIG_DFL);
    if (g_signalPipe[0] >= 0) {
      ::close(g_signalPipe[0]);
      g_signalPipe[0] = -1;
    }
    if (g_signalPipe[1] >= 0) {
      ::close(g_signalPipe[1]);
      g_signalPipe[1] = -1;
    }
  });
  struct sigaction sa{};
  sa.sa_handler = handleTerminationSignal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = SA_RESTART;
  ::sigaction(SIGTERM, &sa, nullptr);
  ::sigaction(SIGINT, &sa, nullptr);
}

constexpr int kPollIntervalMs = 5000;
// Retry delays for recording storage that is unavailable at startup.
constexpr int kStorageRetryFirstMs = 2000;
constexpr int kStorageRetryMaxMs = 60000;
constexpr int kStorageRetryLimitMs = 60 * 60 * 1000;

// The record switch lives in Omakade's own config so one toggle controls the
// display and the recording. Read with the file's mtime so the poll loop stays
// cheap when nothing changed.
class ConfigToggle {
public:
  bool load() {
    // The application id can come from the environment alone, so it is read before
    // the config file is considered: a development build with no config at all can
    // still publish under its own Discord application.
    const QString fromEnvironment = qEnvironmentVariable("OMAKADE_DISCORD_CLIENT_ID").trimmed();
    if (!fromEnvironment.isEmpty()) {
      m_discordClientId = fromEnvironment;
    }
    const QString path = SessionDatabase::defaultConfigPath();
    QFileInfo info(path);
    if (!info.exists()) {
      m_checked = {};
      m_enabled = true;
      m_pauseUnfocused = false;
      m_discordPresence = false;
      m_steamEnabled = true;
      m_epicEnabled = true;
      m_saveSyncEnabled = false;
      m_saveSyncFolder.clear();
      if (fromEnvironment.isEmpty()) m_discordClientId.clear();
      return true;
    }
    if (m_checked == info.lastModified()) {
      return m_enabled;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      return false;
    }
    m_checked = info.lastModified();
    const QString contents = QString::fromUtf8(file.readAll());
    const QRegularExpression pattern(
        QStringLiteral("(?m)^track_play_sessions\\s*=\\s*(true|false)\\s*$"));
    const QRegularExpressionMatch match = pattern.match(contents);
    m_enabled = !match.hasMatch() || match.captured(1) == QStringLiteral("true");
    // Pause-on-unfocus is opt-in, so an absent key means off.
    const QRegularExpression pausePattern(
        QStringLiteral("(?m)^pause_unfocused_sessions\\s*=\\s*(true|false)\\s*$"));
    const QRegularExpressionMatch pauseMatch = pausePattern.match(contents);
    m_pauseUnfocused = pauseMatch.hasMatch() && pauseMatch.captured(1) == QStringLiteral("true");
    // Discord Rich Presence is opt-in too, and only meaningful with an application
    // id to publish under.
    const QRegularExpression presencePattern(
        QStringLiteral("(?m)^discord_presence\\s*=\\s*(true|false)\\s*$"));
    const QRegularExpressionMatch presenceMatch = presencePattern.match(contents);
    m_discordPresence =
        presenceMatch.hasMatch() && presenceMatch.captured(1) == QStringLiteral("true");
    m_steamEnabled = SteamInstalls::sourceEnabled(contents);
    m_epicEnabled = EpicGames::sourceEnabled(contents);
    const QRegularExpression syncEnabledPattern(
        QStringLiteral("(?m)^save_sync_enabled\\s*=\\s*(true|false)\\s*$"));
    const auto syncEnabledMatch = syncEnabledPattern.match(contents);
    m_saveSyncEnabled =
        syncEnabledMatch.hasMatch() && syncEnabledMatch.captured(1) == QStringLiteral("true");
    const QRegularExpression syncFolderPattern(
        QStringLiteral("(?m)^save_sync_folder\\s*=\\s*(\"(?:[^\"\\\\]|\\\\.)*\")\\s*$"));
    const auto syncFolderMatch = syncFolderPattern.match(contents);
    m_saveSyncFolder.clear();
    if (syncFolderMatch.hasMatch()) {
      const auto arr =
          QJsonDocument::fromJson("[" + syncFolderMatch.captured(1).toUtf8() + "]").array();
      if (!arr.isEmpty() && arr.first().isString()) {
        m_saveSyncFolder = arr.first().toString().trimmed();
      }
    }
    // The Discord application id the presence is published under. Discord shows the
    // application's own name, so this only selects which one it is. The environment
    // variable read at the top of this method wins over the config file.
    if (fromEnvironment.isEmpty()) {
      const QRegularExpression idPattern(
          QStringLiteral("(?m)^discord_client_id\\s*=\\s*\"([0-9]{5,32})\"\\s*$"));
      const QRegularExpressionMatch idMatch = idPattern.match(contents);
      m_discordClientId = idMatch.hasMatch() ? idMatch.captured(1) : QString{};
    }
    return m_enabled;
  }

  [[nodiscard]] bool pauseUnfocused() const { return m_pauseUnfocused; }
  [[nodiscard]] bool discordPresence() const { return m_discordPresence; }
  [[nodiscard]] bool steamEnabled() const { return m_steamEnabled; }
  [[nodiscard]] bool epicEnabled() const { return m_epicEnabled; }
  [[nodiscard]] bool saveSyncEnabled() const { return m_saveSyncEnabled; }
  [[nodiscard]] QString saveSyncFolder() const { return m_saveSyncFolder; }
  [[nodiscard]] QString discordClientId() const { return m_discordClientId; }

private:
  QDateTime m_checked;
  bool m_enabled = true;
  bool m_pauseUnfocused = false;
  bool m_discordPresence = false;
  bool m_steamEnabled = true;
  bool m_epicEnabled = true;
  bool m_saveSyncEnabled = false;
  QString m_saveSyncFolder;
  QString m_discordClientId;
};

} // namespace

int main(int argc, char* argv[]) {
  QCoreApplication app(argc, argv);
  QCoreApplication::setApplicationName(QStringLiteral("omakade-sessiond"));
  installTerminationHandlers(app);
  // The daemon starts at login, often before the app, so it secures the folders too.
  PrivateStorage::secureDefaults();

  // Own the control endpoint before any thread can listen or unlink it. This also
  // protects guide-only startup and survives unavailable recording storage.
  QLockFile instance(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/omakade-sessiond.lock");
  instance.setStaleLockTime(0);
  if (!instance.tryLock(0)) { qWarning("omakade-sessiond: recorder already running or guide instance lock is unavailable"); return 1; }

  // A highlight recorder outlives its daemon only if the daemon was killed before it could
  // ask; end any such leftover before a new one starts on the same display.
  ReplayBuffer::reapOrphans();

  // Authoritative live-session state shared in-process with ResidentGuide and published
  // atomically to $XDG_RUNTIME_DIR/omakade/live-sessions.json for the Omakade UI.
  auto liveStore = std::make_shared<LiveSessions::Store>(LiveSessions::defaultSnapshotPath());

  // The recorder uses synchronous procfs/database polls. Keep guide input and IPC on
  // an independent event loop, with no GUI application or library models.
  QThread guideThread;
  QObject guideOwner; guideOwner.moveToThread(&guideThread);
  QObject::connect(&guideThread, &QThread::started, &guideOwner, [&guideOwner, liveStore] {
    new ResidentGuide(liveStore, &guideOwner);
  });
  guideThread.start();
  const auto stopGuide = [&] {
    liveStore->clear();
    QMetaObject::invokeMethod(&guideOwner, [&guideOwner] { qDeleteAll(guideOwner.children()); }, Qt::BlockingQueuedConnection);
    guideThread.quit(); guideThread.wait();
  };
  QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, stopGuide);
  if (app.arguments().contains("--guide-only")) return app.exec();

  const QString databasePath = SessionDatabase::defaultDatabasePath();
  // One owner per database, including manually started copies of the daemon.
  QLockFile owner(databasePath + QStringLiteral(".sessiond.lock"));
  owner.setStaleLockTime(0);
  QSqlDatabase database;
  // Set when the last try found another recorder holding the database lock.
  bool lockHeld = false;
  // Returns why recording storage is unavailable, or nothing once it is ready.
  const auto openStorage = [&]() -> QString {
    lockHeld = false;
    if (!PrivateStorage::makeDirectory(QFileInfo(databasePath).absolutePath()))
      return QStringLiteral("could not create the data directory");
    if (!owner.tryLock(0)) {
      lockHeld = owner.error() == QLockFile::LockFailedError;
      return QStringLiteral("recorder already running or its lock is unavailable");
    }
    if (SessionDatabase::open(database, databasePath, QStringLiteral("omakade-sessiond")))
      return {};
    // Not recording, so the lock must not tell the app a recorder is running.
    database.close();
    database = QSqlDatabase();
    QSqlDatabase::removeDatabase(QStringLiteral("omakade-sessiond"));
    owner.unlock();
    return QStringLiteral("could not open the play session database");
  };
  QString profileError;
  const ProcessProfileSet profiles = ProcessMatcher::load(ProcessMatcher::profilesPath(), &profileError);
  if (!profileError.isEmpty()) {
    qWarning("omakade-sessiond: %s", qPrintable(profileError));
  }

  ConfigToggle toggle;
  LiveSessions::Tracker liveTracker;
  std::unique_ptr<SessionRecorder> recorder;
  bool storageReady = false;
  bool storageWarned = false;
  bool storageGaveUp = false;
  bool journalWasAvailable = false;
  bool pendingBlanketClose = false;
  int storageDelayMs = kStorageRetryFirstMs;
  int storageWaitedMs = 0;
  qint64 storageNextRetryMs = 0;
  QElapsedTimer storageClock;
  storageClock.start();
  // Titles for games an emulator loaded from its own file picker. The index is
  // rebuilt when the library database changes on disk (a scan or a source load),
  // and it is empty on any failure, which leaves attribution exactly as it was.
  SessionTitleIndex titleIndex;
  qint64 libraryTitleToken = 0;
  bool indexed = false;
  std::optional<qint64> titleVersion;
  // data_version compares commits from other connections. The recorder's own writes
  // use this connection and never touch the library caches.
  const auto dataVersion = [&]() -> std::optional<qint64> {
    if (!storageReady) return std::nullopt;
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("PRAGMA main.data_version")) || !query.next())
      return std::nullopt;
    return query.value(0).toLongLong();
  };
  const auto refreshTitles = [&](std::optional<qint64> version) {
    if (!storageReady) return;
    if (version && version == titleVersion) return;
    const qint64 token = SessionTitleIndex::cacheChangeToken(database);
    if (!token) return;
    if (indexed && token == libraryTitleToken) {
      titleVersion = version;
      return;
    }
    if (titleIndex.refresh(database)) {
      if (!indexed && titleIndex.isEmpty())
        qInfo("omakade-sessiond: no game titles available for window-title attribution");
      libraryTitleToken = token;
      titleVersion = version;
      indexed = true;
    }
  };
  // One poll's matches, plus the focus check that goes with the same window
  // snapshot so matches and focus can never disagree.
  struct Poll {
    QVector<SessionMatch> matches;
    std::function<bool(qint64)> unfocused;
  };
  // Evidence from an emulator's own records for a game it loaded from its own file picker.
  // The daemon owns the instance so its per-process state spans polls; a fresh process is
  // baselined on first sight and attributed only once its record shows the game advancing.
  std::vector<std::unique_ptr<AttributionAdapter::Adapter>> attribution;
  attribution.push_back(AttributionAdapter::dolphinTimePlayed());
  attribution.push_back(AttributionAdapter::pcsx2Emulog());
  struct InstallCache {
    QHash<QString, QString> games;
    std::optional<qint64> version;
  };
  using XodusPaths = QVector<QPair<QString, QString>>;
  struct XodusCache {
    XodusPaths games;
    std::optional<qint64> version;
  };
  const auto refreshInstalls = [&](auto& cache, std::optional<qint64> version,
                                    const QString& table, const auto& read) {
    if (!storageReady) return;
    if (version && version == cache.version) return;
    if (auto fresh = read(database)) {
      cache.games = std::move(*fresh);
      cache.version = version;
      return;
    }
    // A missing cache is normal before a source is first used. Cache that empty result
    // until the schema changes. A failed read of an existing cache keeps its last good map.
    QSqlQuery schema(database);
    schema.prepare(QStringLiteral("SELECT COUNT(*) FROM sqlite_schema WHERE name = ?"));
    schema.addBindValue(table);
    if (schema.exec() && schema.next() && schema.value(0).toInt() == 0) {
      cache.games.clear();
      cache.version = version;
    }
  };
  const auto readXodus = [](const QSqlDatabase& db) -> std::optional<XodusPaths> {
    XodusPaths games;
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("SELECT wine_prefix, install_path FROM xodus_games "
                                   "WHERE wine_prefix <> '' AND install_path <> ''")))
      return std::nullopt;
    while (query.next())
      games.append({query.value(0).toString(), query.value(1).toString()});
    if (query.lastError().isValid()) return std::nullopt;
    return games;
  };
  struct LauncherCache {
    QVector<LauncherInstalls::Record> records;
    std::optional<qint64> version;
  };
  XodusCache xodus;
  InstallCache steam, epic;
  LauncherCache universalLaunchers;
  const auto refreshLaunchers = [&](std::optional<qint64> version) {
    if (!storageReady) return;
    if (version && version == universalLaunchers.version) return;
    if (auto fresh = LauncherInstalls::read(database)) {
      universalLaunchers.records = std::move(*fresh);
      universalLaunchers.version = version;
    }
  };
  const auto xodusMatches = [&](const QVector<ProcessSnapshot>& processes,
                                 std::optional<qint64> version) {
    if (!storageReady) return QVector<SessionMatch>{};
    refreshInstalls(xodus, version, QStringLiteral("xodus_games"), readXodus);
    // Prefix symlinks can change independently of SQLite. Resolve them only when
    // there is a Wine process to match.
    if (xodus.games.isEmpty()) return QVector<SessionMatch>{};
    const bool hasWine = std::any_of(processes.cbegin(), processes.cend(), [](const auto& process) {
      return !process.winePrefix.isEmpty();
    });
    if (!hasWine) return QVector<SessionMatch>{};
    QHash<QString, QString> paths;
    for (const auto& [prefix, path] : std::as_const(xodus.games)) {
      const QString canonical = QFileInfo(prefix).canonicalFilePath();
      paths.insert(canonical.isEmpty() ? QDir::cleanPath(prefix) : canonical, path);
    }
    return ProcessMatcher::matchWinePrefixes(processes, paths, QStringLiteral("Xodus Nexus"));
  };
  ProcessMatcher::SteamLaunchState steamState;
  const auto steamMatches = [&](const QVector<ProcessSnapshot>& processes,
                                 std::optional<qint64> version) {
    if (!storageReady || !toggle.steamEnabled()) return QVector<SessionMatch>{};
    refreshInstalls(steam, version, QStringLiteral("installations"), SteamInstalls::read);
    // A reaper is matched once it has run long enough to show whether it starts an emulator.
    const qint64 uptime = ProcFs::uptimeTicks();
    const qint64 settledBefore =
        uptime < 0 ? std::numeric_limits<qint64>::max()
                   : uptime - ProcessMatcher::kSteamSettleSeconds * ::sysconf(_SC_CLK_TCK);
    return ProcessMatcher::matchSteamLaunches(processes, steam.games, profiles, settledBefore,
                                              &steamState);
  };
  const auto epicMatches = [&](const QVector<ProcessSnapshot>& processes,
                                std::optional<qint64> version) {
    if (!storageReady || !toggle.epicEnabled()) return QVector<SessionMatch>{};
    refreshInstalls(epic, version, QStringLiteral("epic_games"), EpicGames::read);
    return ProcessMatcher::matchEpicGames(processes, epic.games,
                                          EpicGames::compatDataRoot(EpicGames::dataRoot()));
  };
  // Matches found from a launcher's own process markers rather than the emulator profiles.
  const auto launcherMatches = [&](const QVector<ProcessSnapshot>& processes,
                                    std::optional<qint64> version,
                                    const QVector<SessionMatch>& alreadyMatched = {}) {
    if (!storageReady) return QVector<SessionMatch>{};
    QVector<SessionMatch> primary =
        xodusMatches(processes, version) + steamMatches(processes, version) +
        epicMatches(processes, version);
    // Enforce one process -> one session precedence: emulators, Steam (including Steam
    // reapers still in their 10-second settle window), Xodus, and Epic claim their
    // process trees before universal launcher/manual matching runs.
    QSet<qint64> claimed;
    for (const SessionMatch& m : alreadyMatched) {
      claimed.unite(ProcFs::processTree(processes, m.pid));
    }
    for (const SessionMatch& m : primary) {
      claimed.unite(ProcFs::processTree(processes, m.pid));
    }
    if (toggle.steamEnabled()) {
      for (const ProcessSnapshot& proc : processes) {
        const QString appId = ProcessMatcher::steamLaunchAppId(proc.arguments);
        if (!appId.isEmpty() && steam.games.contains(appId)) {
          claimed.unite(ProcFs::processTree(processes, proc.pid));
        }
      }
    }
    refreshLaunchers(version);
    primary += LauncherInstalls::matchProcesses(processes, universalLaunchers.records, claimed);
    return primary;
  };
  const auto ensureRecorder = [&](qint64 nowWall, bool recordingEnabled) {
    if (recorder != nullptr || !storageReady) return;
    // Defer constructing SessionRecorder (and opening/creating the durable journal) when
    // recording is disabled and no pre-existing open sessions or journal need cleanup,
    // guaranteeing zero journal bytes written while history recording is off.
    if (!recordingEnabled && !QFileInfo::exists(databasePath + QStringLiteral(".journal")) &&
        SessionDatabase::openSessions(database).isEmpty()) {
      return;
    }
    recorder = std::make_unique<SessionRecorder>(database);
    journalWasAvailable = recorder->journalAvailable();
    if (recordingEnabled) {
      const QVector<ProcessSnapshot> processes = ProcFs::listProcesses();
      const QVector<SessionMatch> emulatorMatches = ProcessMatcher::match(processes, profiles);
      recorder->recover(processes, profiles, nowWall,
                        launcherMatches(processes, dataVersion(), emulatorMatches));
    } else {
      recorder->endAll(nowWall);
      if (recorder->takeStorageFailure()) {
        pendingBlanketClose = true;
        qWarning("omakade-sessiond: session storage failed while closing prior sessions; retrying");
        AppNotify::send("tracking-storage-error");
      }
    }
  };
  const auto tryOpenStorage = [&](qint64 nowWall, bool initial) {
    if (storageReady || storageGaveUp) return;
    if (!initial && storageClock.elapsed() < storageNextRetryMs) return;
    const QString storageError = openStorage();
    if (storageError.isEmpty()) {
      storageReady = true;
      refreshTitles(dataVersion());
      if (!initial) {
        qInfo("omakade-sessiond: recording storage is available");
      }
      ensureRecorder(nowWall, toggle.load());
      return;
    }
    if (initial) {
      qWarning("omakade-sessiond: %s; retrying while live detection continues",
               qPrintable(storageError));
    }
    // Another recorder owning the database is still recording, so only real storage
    // trouble is shown in the app, once, whichever try first runs into it.
    if (!lockHeld && !storageWarned) {
      AppNotify::send("tracking-storage-error");
      storageWarned = true;
    }
    if (storageWaitedMs >= kStorageRetryLimitMs) {
      qWarning("omakade-sessiond: recording is unavailable for this session: %s",
               qPrintable(storageError));
      storageGaveUp = true;
      return;
    }
    storageNextRetryMs = storageClock.elapsed() + storageDelayMs;
    storageWaitedMs += storageDelayMs;
    storageDelayMs = qMin(storageDelayMs * 2, kStorageRetryMaxMs);
  };
  const auto pollOnce = [&] {
    Poll result;
    // The index the adapter resolves identities through has to stay current whether or not a
    // compositor is available: a game the library gained after the daemon started is exactly
    // what a session with no title still needs to resolve. The rebuild is guarded by a cache
    // fingerprint, so this is a cheap check rather than a reload.
    const auto version = dataVersion();
    refreshTitles(version);
    const QVector<ProcessSnapshot> processes = ProcFs::listProcesses();
    // The file freshness window is measured against the poll's own wall clock, so one poll
    // cannot read evidence as fresher than the moment it was observed.
    const qint64 pollWall = QDateTime::currentSecsSinceEpoch();
    QByteArray clients;
    const bool compositor = !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") &&
                            HyprlandEval::command({"clients", "-j"}, &clients);
    const auto windows = HyprlandWindows::parse(clients);
    const ProcessMatcher::AttributionResolver attribute =
        [&](qint64 pid, qint64 procStart, const QString& emulator) {
          for (const auto& adapter : attribution) {
            AttributionAdapter::Result attributed = adapter->attribute(
                emulator, pid, procStart, pollWall,
                [&titleIndex](const QString& identity, const QString& forEmulator) {
                  return titleIndex.pathForGameId(identity, forEmulator);
                });
            if (!attributed.attributed() && !attributed.refused) {
              continue;
            }
            if (attributed.stale && indexed && !windows.isEmpty()) {
              // A stopped record can mean paused play or a return to the emulator's own menu.
              // The window separates them, and only the same game keeps the session running.
              attributed = AttributionAdapter::resolveStoppedHeartbeat(
                  attributed,
                  titleIndex.pathForWindowTitle(
                      HyprlandWindows::titleForPid(windows, pid), emulator));
            }
            if (attributed.attributed() || attributed.refused) {
              return attributed;
            }
          }
          return AttributionAdapter::Result{};
        };
    if (!indexed || !compositor) {
      result.matches =
          ProcessMatcher::matchWithAttribution(processes, profiles, {}, {}, attribute);
      result.matches += launcherMatches(processes, version, result.matches);
      return result;
    }
    result.matches = ProcessMatcher::matchWithAttribution(
        processes, profiles,
        [&windows](qint64 pid) { return HyprlandWindows::titleForPid(windows, pid); },
        [&titleIndex](const QString& title, const QString& emulator) {
          return titleIndex.pathForWindowTitle(title, emulator);
        },
        attribute);
    result.matches += launcherMatches(processes, version, result.matches);
    // The snapshot is copied into the predicate, so the answer describes the poll
    // that produced these matches rather than a later moment. A session's process can
    // start the one that owns the window, as Steam's reaper does, so the whole tree is
    // asked about.
    result.unfocused = [windows, processes](qint64 pid) {
      return HyprlandWindows::isUnfocused(windows, ProcFs::processTree(processes, pid));
    };
    return result;
  };
  const auto syncLive = [&](const Poll& result, qint64 nowWall) {
    liveTracker.setPauseUnfocused(toggle.pauseUnfocused());
    const auto titleFor = [&](const QString& source, const QString& gamePath) -> QString {
      for (const LauncherInstalls::Record& rec : std::as_const(universalLaunchers.records)) {
        if (rec.source == source && rec.sessionKey == gamePath && !rec.title.isEmpty()) {
          return rec.title;
        }
      }
      return storageReady ? SteamInstalls::sessionTitle(database, source, gamePath) : QString{};
    };
    const auto prefixFor = [&](const QString& source, const QString& gamePath) -> QString {
      if (source == EpicGames::kSource) {
        if (const QString app = epic.games.key(gamePath); !app.isEmpty())
          return EpicGames::winePrefix(EpicGames::dataRoot(), app);
      }
      for (const LauncherInstalls::Record& rec : std::as_const(universalLaunchers.records)) {
        if (rec.source == source && rec.sessionKey == gamePath && !rec.winePrefix.isEmpty())
          return rec.winePrefix;
      }
      return {};
    };
    const QVector<LiveSessions::Entry> liveEntries = liveTracker.sync(
        result.matches, nowWall, titleFor,
        toggle.pauseUnfocused() ? result.unfocused : std::function<bool(qint64)>{}, prefixFor);
    liveStore->setEntries(liveEntries, nowWall);
    return liveEntries;
  };

  // Start live detection immediately even if recording storage is temporarily unavailable;
  // storage retries happen inside the poll loop without blocking the guide or Now Playing.
  const qint64 nowWall = QDateTime::currentSecsSinceEpoch();
  tryOpenStorage(nowWall, true);
  const Poll initialPoll = pollOnce();
  syncLive(initialPoll, nowWall);

  // Discord Rich Presence, when it is switched on and an application id is
  // configured. The client is rebuilt when the application id changes, because the
  // daemon starts before any config exists and the id can appear later. It is inert
  // with no id, so nothing is attempted until one is set.
  std::unique_ptr<DiscordPresence::Client> presence;
  QString presenceClientId;
  const auto publishPresence = [&](const QVector<LiveSessions::Entry>& liveEntries) {
    const QString clientId = toggle.discordClientId();
    if (presence == nullptr || clientId != presenceClientId) {
      // A different application, or the first one seen, plus anything already
      // published belongs to the old client and has to be re-sent.
      presenceClientId = clientId;
      presence = std::make_unique<DiscordPresence::Client>(
          clientId, DiscordPresence::socketCandidates(
                        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)));
    }
    // Switching the toggle off or losing sight of every game clears the presence
    // rather than leaving a stale game showing. Live detection feeds presence even when
    // local playtime history recording is turned off.
    const QVector<LiveSessions::Entry> active =
        toggle.discordPresence() ? liveEntries : QVector<LiveSessions::Entry>{};
    QJsonObject activity;
    if (!active.isEmpty()) {
      const QString title =
          !active.first().name.isEmpty()
              ? active.first().name
              : (storageReady ? SteamInstalls::sessionTitle(database, active.first().source,
                                                            active.first().gamePath)
                              : QFileInfo(active.first().gamePath).completeBaseName());
      activity = DiscordPresence::sessionActivity(
          title, active.first().source, active.first().startedAt, static_cast<int>(active.size()));
    }
    presence->publishActivity(activity);
  };

  QTimer poll;
  bool saveSyncInFlight = false;
  QFutureWatcher<SaveSync::PendingPassReport> saveSyncWatcher;
  QObject::connect(&saveSyncWatcher, &QFutureWatcher<SaveSync::PendingPassReport>::finished, [&] {
    saveSyncInFlight = false;
    const SaveSync::PendingPassReport report = saveSyncWatcher.result();
    if (report.completed > 0 || !report.conflicts.isEmpty()) {
      AppNotify::send("save-sync-changed");
    }
    if (!report.conflicts.isEmpty()) {
      const QString notifier =
          QStandardPaths::findExecutable(QStringLiteral("omarchy-notification-send"));
      if (!notifier.isEmpty()) {
        const QString gameName = !report.conflicts.first().title.isEmpty()
                                     ? report.conflicts.first().title
                                     : report.conflicts.first().portableId;
        QProcess::startDetached(
            notifier,
            {QStringLiteral("Save sync conflict"),
             QStringLiteral("%1 changed on both machines. Open Omakade Save Backups to choose.")
                 .arg(gameName)});
      }
    }
  });
  QObject::connect(&poll, &QTimer::timeout, [&] {
    const qint64 pollWall = QDateTime::currentSecsSinceEpoch();
    tryOpenStorage(pollWall, false);
    const bool recordHistory = toggle.load();
    const Poll result = pollOnce();
    const QVector<LiveSessions::Entry> liveEntries = syncLive(result, pollWall);
    if (recordHistory) {
      ensureRecorder(pollWall, true);
      pendingBlanketClose = false;
      if (recorder != nullptr) {
        recorder->setPauseUnfocused(toggle.pauseUnfocused());
        recorder->sync(result.matches, pollWall,
                       toggle.pauseUnfocused() ? result.unfocused
                                               : std::function<bool(qint64)>{});
      }
    } else if (recorder != nullptr) {
      if (recorder->activeCount() > 0 || recorder->pendingCloseCount() > 0 || pendingBlanketClose) {
        recorder->endAll(pollWall);
        if (recorder->takeStorageFailure()) {
          pendingBlanketClose = true;
          qWarning("omakade-sessiond: session storage failed; pending progress may be lost if the "
                   "recorder exits");
          AppNotify::send("tracking-storage-error");
        } else {
          pendingBlanketClose = false;
        }
      }
    }
    publishPresence(liveEntries);
    // Mark queued save-sync jobs whose source matches a live session as seenRunning so slow cold
    // starts are never dropped prematurely and unrelated Steam games never mark an emulator job.
    if (!liveEntries.isEmpty() && toggle.saveSyncEnabled()) {
      QStringList activeSources;
      activeSources.reserve(liveEntries.size());
      for (const LiveSessions::Entry& entry : liveEntries) {
        if (!entry.source.isEmpty() && !activeSources.contains(entry.source)) {
          activeSources.append(entry.source);
        }
      }
      SaveSync::markPendingJobsRunning(SaveSync::defaultStateDir(), activeSources);
    }
    // Surviving exit observer runs on a single-flight background worker so slow or stalled
    // NAS/Syncthing folders never block live-session polling, Discord presence, or the guide.
    if (toggle.saveSyncEnabled() && !toggle.saveSyncFolder().isEmpty() && liveEntries.isEmpty() &&
        !saveSyncInFlight && !SaveSync::loadPendingJobs(SaveSync::defaultStateDir()).isEmpty()) {
      saveSyncInFlight = true;
      const QString stateDir = SaveSync::defaultStateDir();
      const QString syncFolder = toggle.saveSyncFolder();
      const ProcessProfileSet profilesCopy = profiles;
      const QVector<LauncherInstalls::Record> launchersCopy = universalLaunchers.records;
      saveSyncWatcher.setFuture(QtConcurrent::run([stateDir, syncFolder, profilesCopy, launchersCopy] {
        const auto freshRunning = [&] {
          const QVector<ProcessSnapshot> procs = ProcFs::listProcesses();
          // Conservatively treat any running configured emulator binary as active so games
          // opened through an emulator's file picker (no ROM path in argv) are never overwritten.
          for (const ProcessSnapshot& proc : procs) {
            const QString commLower = proc.comm.toLower();
            const QString exeName = QFileInfo(proc.exePath).fileName().toLower();
            const QString arg0Name =
                proc.arguments.isEmpty() ? QString() : QFileInfo(proc.arguments.first()).fileName().toLower();
            for (const SessionProcessProfile& profile : profilesCopy.emulators) {
              for (const QString& bin : profile.binaries) {
                const QString binLower = bin.toLower();
                if ((!commLower.isEmpty() && commLower == binLower) ||
                    (!exeName.isEmpty() && exeName == binLower) ||
                    (!arg0Name.isEmpty() && arg0Name == binLower)) {
                  return true;
                }
              }
              for (const QString& ep : profile.executablePaths) {
                if (!ep.isEmpty() && (proc.exePath == ep ||
                                      (!proc.arguments.isEmpty() && proc.arguments.first() == ep))) {
                  return true;
                }
              }
            }
          }
          const auto emuMatches = ProcessMatcher::match(procs, profilesCopy);
          if (!emuMatches.isEmpty()) return true;
          return !LauncherInstalls::matchProcesses(procs, launchersCopy).isEmpty();
        };
        return SaveSync::processPendingJobs(stateDir, syncFolder, freshRunning, 2);
      }));
    }
    if (recorder != nullptr) {
      if (recorder->takeStorageFailure()) {
        qWarning("omakade-sessiond: session storage failed; pending progress may be lost if the "
                 "recorder exits");
        AppNotify::send("tracking-storage-error");
      }
      // The durable journal reports its own trouble rather than dropping accepted work in
      // silence: a corrupt file was set aside once, and a full journal refuses new records.
      if (recorder->takeJournalCorruptRecovered()) {
        qWarning("omakade-sessiond: a corrupt session journal was preserved and replaced");
        AppNotify::send("tracking-journal-corrupt");
      }
      if (recorder->takeJournalCapacityWarning()) {
        qWarning("omakade-sessiond: the session journal is at capacity; further refused writes are "
                 "not durable until it drains");
        AppNotify::send("tracking-journal-full");
      }
      const bool journalAvailable = recorder->journalAvailable();
      if (journalWasAvailable && !journalAvailable) {
        qWarning("omakade-sessiond: the session journal storage is unavailable");
        AppNotify::send("tracking-journal-corrupt");
      }
      journalWasAvailable = journalAvailable;
      const QStringList rescans = recorder->takeRescanRequests();
      for (const QString& source : rescans) {
        AppNotify::send(QStringLiteral("rescan %1").arg(source).toUtf8());
      }
    }
  });
  poll.start(kPollIntervalMs);
  return app.exec();
}
