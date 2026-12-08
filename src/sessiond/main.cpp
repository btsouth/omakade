#include "tracking/AppNotify.h"
#include "guide/ResidentGuide.h"
#include "highlights/ReplayBuffer.h"
#include <QThread>
#include "tracking/AttributionAdapter.h"
#include "tracking/DiscordPresence.h"
#include "tracking/HyprlandWindows.h"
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
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTimer>
#include <limits>
#include <memory>
#include <optional>
#include <unistd.h>
#include <vector>

namespace {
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
      return false;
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
  [[nodiscard]] QString discordClientId() const { return m_discordClientId; }

private:
  QDateTime m_checked;
  bool m_enabled = true;
  bool m_pauseUnfocused = false;
  bool m_discordPresence = false;
  bool m_steamEnabled = true;
  bool m_epicEnabled = true;
  QString m_discordClientId;
};

} // namespace

int main(int argc, char* argv[]) {
  QCoreApplication app(argc, argv);
  QCoreApplication::setApplicationName(QStringLiteral("omakade-sessiond"));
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

  // The recorder uses synchronous procfs/database polls. Keep guide input and IPC on
  // an independent event loop, with no GUI application or library models.
  QThread guideThread;
  QObject guideOwner; guideOwner.moveToThread(&guideThread);
  QObject::connect(&guideThread, &QThread::started, &guideOwner, [&guideOwner] { new ResidentGuide(&guideOwner); });
  guideThread.start();
  const auto stopGuide = [&] {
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
  // Storage can be briefly unavailable at login, such as a data disk that is still
  // mounting or a recorder copy that is still exiting. The guide keeps running while
  // recording retries on a growing delay, and gives up after about an hour.
  QString storageError = openStorage();
  if (!storageError.isEmpty()) {
    qWarning("omakade-sessiond: %s; retrying", qPrintable(storageError));
    int delayMs = kStorageRetryFirstMs;
    int waitedMs = 0;
    bool warned = false;
    while (!storageError.isEmpty()) {
      // Another recorder owning the database is still recording, so only real storage
      // trouble is shown in the app, once, whichever try first runs into it.
      if (!lockHeld && !warned) {
        AppNotify::send("tracking-storage-error");
        warned = true;
      }
      if (waitedMs >= kStorageRetryLimitMs) {
        qWarning("omakade-sessiond: recording is unavailable for this session: %s",
                 qPrintable(storageError));
        return app.exec(); // The guide remains usable.
      }
      QEventLoop wait;
      QTimer::singleShot(delayMs, &wait, &QEventLoop::quit);
      wait.exec();
      waitedMs += delayMs;
      delayMs = qMin(delayMs * 2, kStorageRetryMaxMs);
      storageError = openStorage();
    }
    qInfo("omakade-sessiond: recording storage is available");
  }

  QString profileError;
  const ProcessProfileSet profiles = ProcessMatcher::load(ProcessMatcher::profilesPath(), &profileError);
  if (!profileError.isEmpty()) {
    qWarning("omakade-sessiond: %s", qPrintable(profileError));
  }

  ConfigToggle toggle;
  SessionRecorder recorder(database);
  // Titles for games an emulator loaded from its own file picker. The index is
  // rebuilt when the library database changes on disk (a scan or a source load),
  // and it is empty on any failure, which leaves attribution exactly as it was.
  SessionTitleIndex titleIndex;
  qint64 libraryTitleToken = SessionTitleIndex::cacheChangeToken(database);
  bool indexed = titleIndex.refresh(database);
  if (indexed && titleIndex.isEmpty()) {
    qInfo("omakade-sessiond: no game titles available for window-title attribution");
  }
  const auto refreshTitles = [&] {
    // Rebuild only when something the index reads has changed. Watching the database
    // file is not usable: the recorder shares that file, and its own session writes move
    // the write-ahead log's timestamp, so a file-based guard would rebuild the whole
    // index on every poll while a game runs. The token fingerprints the cache contents instead,
    // which the recorder never touches.
    const qint64 token = SessionTitleIndex::cacheChangeToken(database);
    if (indexed && token == libraryTitleToken) {
      return;
    }
    if (titleIndex.refresh(database)) {
      libraryTitleToken = token;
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
  // Xodus Nexus games run in a prefix each, which the library records beside the install
  // folder that their history is kept under. The table is small and read fresh each poll,
  // so a game installed after the daemon started is recorded too.
  const auto xodusGames = [&database] {
    QHash<QString, QString> games;
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("SELECT wine_prefix, install_path FROM xodus_games "
                                   "WHERE wine_prefix <> '' AND install_path <> ''")))
      return games;
    while (query.next()) {
      const QString prefix = query.value(0).toString();
      const QString canonical = QFileInfo(prefix).canonicalFilePath();
      games.insert(canonical.isEmpty() ? QDir::cleanPath(prefix) : canonical,
                   query.value(1).toString());
    }
    return games;
  };
  const auto xodusMatches = [&](const QVector<ProcessSnapshot>& processes) {
    return ProcessMatcher::matchWinePrefixes(processes, xodusGames(),
                                             QStringLiteral("Xodus Nexus"));
  };
  // Steam games are recognized by the reaper Steam starts each one under, and recorded
  // against the install folder the library knows them by. The table is read fresh each poll
  // like Xodus Nexus's, so a game installed after the daemon started is recorded too. A read
  // that fails, such as while the database is busy, keeps the last good table rather than
  // ending the running Steam session and opening a new one on the next poll.
  QHash<QString, QString> steamInstalls;
  ProcessMatcher::SteamLaunchState steamState;
  const auto steamMatches = [&](const QVector<ProcessSnapshot>& processes) {
    if (!toggle.steamEnabled()) return QVector<SessionMatch>{};
    if (std::optional<QHash<QString, QString>> fresh = SteamInstalls::read(database))
      steamInstalls = std::move(*fresh);
    // A reaper is matched once it has run long enough to show whether it starts an emulator.
    const qint64 uptime = ProcFs::uptimeTicks();
    const qint64 settledBefore =
        uptime < 0 ? std::numeric_limits<qint64>::max()
                   : uptime - ProcessMatcher::kSteamSettleSeconds * ::sysconf(_SC_CLK_TCK);
    return ProcessMatcher::matchSteamLaunches(processes, steamInstalls, profiles, settledBefore,
                                              &steamState);
  };
  // Epic games run in a prefix each under the launcher's data folder and name their app on
  // the command line. Read fresh each poll like Steam's, keeping the last good table.
  QHash<QString, QString> epicGames;
  const auto epicMatches = [&](const QVector<ProcessSnapshot>& processes) {
    if (!toggle.epicEnabled()) return QVector<SessionMatch>{};
    if (std::optional<QHash<QString, QString>> fresh = EpicGames::read(database))
      epicGames = std::move(*fresh);
    return ProcessMatcher::matchEpicGames(processes, epicGames,
                                          EpicGames::compatDataRoot(EpicGames::dataRoot()));
  };
  // Matches found from a launcher's own process markers rather than the emulator profiles.
  const auto launcherMatches = [&](const QVector<ProcessSnapshot>& processes) {
    return xodusMatches(processes) + steamMatches(processes) + epicMatches(processes);
  };
  const auto pollOnce = [&] {
    Poll result;
    // The index the adapter resolves identities through has to stay current whether or not a
    // compositor is available: a game the library gained after the daemon started is exactly
    // what a session with no title still needs to resolve. The rebuild is guarded by a cache
    // fingerprint, so this is a cheap check rather than a reload.
    refreshTitles();
    const QVector<ProcessSnapshot> processes = ProcFs::listProcesses();
    // The file freshness window is measured against the poll's own wall clock, so one poll
    // cannot read evidence as fresher than the moment it was observed.
    const qint64 pollWall = QDateTime::currentSecsSinceEpoch();
    const bool compositor = HyprlandWindows::available();
    const QVector<HyprlandWindows::Window> windows =
        compositor ? HyprlandWindows::list() : QVector<HyprlandWindows::Window>{};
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
      result.matches += launcherMatches(processes);
      return result;
    }
    result.matches = ProcessMatcher::matchWithAttribution(
        processes, profiles,
        [&windows](qint64 pid) { return HyprlandWindows::titleForPid(windows, pid); },
        [&titleIndex](const QString& title, const QString& emulator) {
          return titleIndex.pathForWindowTitle(title, emulator);
        },
        attribute);
    result.matches += launcherMatches(processes);
    // The snapshot is copied into the predicate, so the answer describes the poll
    // that produced these matches rather than a later moment. A session's process can
    // start the one that owns the window, as Steam's reaper does, so the whole tree is
    // asked about.
    result.unfocused = [windows, processes](qint64 pid) {
      return HyprlandWindows::isUnfocused(windows, ProcFs::processTree(processes, pid));
    };
    return result;
  };
  const qint64 nowWall = QDateTime::currentSecsSinceEpoch();
  if (toggle.load()) {
    const QVector<ProcessSnapshot> processes = ProcFs::listProcesses();
    recorder.recover(processes, profiles, nowWall, launcherMatches(processes));
  } else {
    recorder.endAll(nowWall);
  }

  // Discord Rich Presence, when it is switched on and an application id is
  // configured. The client is rebuilt when the application id changes, because the
  // daemon starts before any config exists and the id can appear later. It is inert
  // with no id, so nothing is attempted until one is set.
  std::unique_ptr<DiscordPresence::Client> presence;
  QString presenceClientId;
  const auto publishPresence = [&] {
    const QString clientId = toggle.discordClientId();
    if (presence == nullptr || clientId != presenceClientId) {
      // A different application, or the first one seen, plus anything already
      // published belongs to the old client and has to be re-sent.
      presenceClientId = clientId;
      presence = std::make_unique<DiscordPresence::Client>(
          clientId, DiscordPresence::socketCandidates(
                        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)));
    }
    // Switching the toggle off, switching recording off or losing sight of every
    // game clears the presence rather than leaving a stale game showing.
    const QVector<SessionRecorder::ActiveInfo> active =
        toggle.discordPresence() ? recorder.activeSessions()
                                 : QVector<SessionRecorder::ActiveInfo>{};
    QJsonObject activity;
    if (!active.isEmpty()) {
      activity = DiscordPresence::sessionActivity(
          SteamInstalls::sessionTitle(database, active.first().emulator, active.first().gamePath),
          active.first().emulator,
          active.first().startedAt, static_cast<int>(active.size()));
    }
    presence->publishActivity(activity);
  };

  QTimer poll;
  // Notify once when the journal first becomes unavailable, rather than every poll.
  bool journalWasAvailable = recorder.journalAvailable();
  QObject::connect(&poll, &QTimer::timeout, [&] {
    if (!toggle.load()) {
      recorder.endAll(QDateTime::currentSecsSinceEpoch());
    } else {
      recorder.setPauseUnfocused(toggle.pauseUnfocused());
      const Poll result = pollOnce();
      recorder.sync(result.matches, QDateTime::currentSecsSinceEpoch(),
                    toggle.pauseUnfocused() ? result.unfocused
                                            : std::function<bool(qint64)>{});
    }
    publishPresence();
    if (recorder.takeStorageFailure()) {
      qWarning("omakade-sessiond: session storage failed; pending progress may be lost if the "
               "recorder exits");
      AppNotify::send("tracking-storage-error");
    }
    // The durable journal reports its own trouble rather than dropping accepted work in
    // silence: a corrupt file was set aside once, and a full journal refuses new records.
    if (recorder.takeJournalCorruptRecovered()) {
      qWarning("omakade-sessiond: a corrupt session journal was preserved and replaced");
      AppNotify::send("tracking-journal-corrupt");
    }
    if (recorder.takeJournalCapacityWarning()) {
      qWarning("omakade-sessiond: the session journal is at capacity; further refused writes are "
               "not durable until it drains");
      AppNotify::send("tracking-journal-full");
    }
    const bool journalAvailable = recorder.journalAvailable();
    if (journalWasAvailable && !journalAvailable) {
      qWarning("omakade-sessiond: the session journal storage is unavailable");
      AppNotify::send("tracking-journal-corrupt");
    }
    journalWasAvailable = journalAvailable;
    const QStringList rescans = recorder.takeRescanRequests();
    for (const QString& source : rescans) {
      AppNotify::send(QStringLiteral("rescan %1").arg(source).toUtf8());
    }
  });
  poll.start(kPollIntervalMs);
  return app.exec();
}
