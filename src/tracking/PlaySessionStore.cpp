#include "tracking/PlaySessionStore.h"

#include "tracking/EpicGames.h"
#include "tracking/LauncherInstalls.h"
#include "tracking/LiveSessions.h"
#include "tracking/ProcFs.h"
#include "tracking/ProcessMatcher.h"
#include "tracking/SessionDatabase.h"
#include "tracking/SessionJournal.h"
#include "tracking/SessionStopper.h"
#include "tracking/SteamInstalls.h"
#include "library/GameRoles.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLockFile>
#include <QPointer>
#include <QProcess>
#include <QSqlQuery>
#include <QSysInfo>
#include <unistd.h>
#include <QTimer>
#include <QUuid>
#include <QVariantMap>

#include <algorithm>
#include <iterator>

namespace {
constexpr int kRefreshIntervalMs = 20000;
// The Now Playing list polls faster than the playtime totals: it is a tiny query
// and the view has to notice a game starting or exiting while it is on screen.
constexpr int kNowPlayingIdleIntervalMs = 3000;
constexpr int kNowPlayingActiveIntervalMs = 1000;

// A running session is identified by its pid together with the procfs start time it
// was recorded with, never by the pid alone. A relaunch can reuse a pid, and the two
// sessions must not be confused for one another.
QString identityFor(qint64 pid, qint64 procStart) {
  return QStringLiteral("%1:%2").arg(pid).arg(procStart);
}

// The key a pending stop is remembered under. A game's identity has to include the
// game itself: an emulator can load a different game inside the same process (from its
// own file picker) and does so on the same pid and procfs start time, so keying on the
// process alone would hand the new game the previous game's stop state and offer it a
// force stop nobody asked for.
QString stopKeyFor(qint64 pid, qint64 procStart, const QString& gamePath) {
  return QStringLiteral("%1|%2").arg(identityFor(pid, procStart), gamePath);
}
} // namespace

PlaySessionStore::PlaySessionStore(const QString& databasePath, QObject* parent)
    : QObject(parent),
      m_connectionName(QStringLiteral("omakade-sessions-%1").arg(QUuid::createUuid().toString())),
      m_liveSnapshotPath(LiveSessions::defaultSnapshotPath()) {
  m_stopClock.start();
  m_databasePath = databasePath;
  m_valid = SessionDatabase::open(m_database, databasePath, m_connectionName);
  refresh();
  m_refreshTimer = new QTimer(this);
  m_refreshTimer->setInterval(kRefreshIntervalMs);
  connect(m_refreshTimer, &QTimer::timeout, this, &PlaySessionStore::refresh);
  m_refreshTimer->start();
  m_nowPlayingTimer = new QTimer(this);
  m_nowPlayingTimer->setInterval(kNowPlayingIdleIntervalMs);
  connect(m_nowPlayingTimer, &QTimer::timeout, this, &PlaySessionStore::refreshNowPlaying);
  m_nowPlayingTimer->start();
  refreshNowPlaying();
}

PlaySessionStore::~PlaySessionStore() {
  m_refreshTimer->stop();
  m_nowPlayingTimer->stop();
  m_database.close();
  m_database = {};
  QSqlDatabase::removeDatabase(m_connectionName);
}

bool PlaySessionStore::recorderOwnsDatabase(const QString& databasePath) {
  QLockFile owner(databasePath + QStringLiteral(".sessiond.lock"));
  qint64 pid = 0;
  QString hostname, application;
  if (!owner.getLockInfo(&pid, &hostname, &application) || pid <= 0 ||
      hostname != QSysInfo::machineHostName() || application != QStringLiteral("omakade-sessiond"))
    return false;
  const QFileInfo process(QStringLiteral("/proc/%1").arg(pid));
  const QFileInfo executable(QStringLiteral("/proc/%1/exe").arg(pid));
  QString exeName = QFileInfo(executable.symLinkTarget()).fileName();
  if (exeName.endsWith(QStringLiteral(" (deleted)"))) {
    exeName.chop(10);
  }
  return process.ownerId() == static_cast<uint>(geteuid()) &&
         exeName == QStringLiteral("omakade-sessiond");
}

void PlaySessionStore::startService() {
  if (m_serviceBusy) return;
  m_serviceBusy = true;
  m_serviceError.clear();
  emit serviceStatusChanged();

  auto* proc = new QProcess(this);
  auto* timer = new QTimer(proc);
  timer->setSingleShot(true);
  QPointer<PlaySessionStore> self(this);
  auto finished = std::make_shared<bool>(false);
  const auto complete = [self, proc, timer, finished](bool ok, const QString& detail) {
    if (*finished) return;
    *finished = true;
    timer->stop();
    proc->deleteLater();
    if (!self) return;
    self->m_serviceBusy = false;
    self->m_serviceError = ok ? QString() : detail;
    emit self->serviceStatusChanged();
    self->refreshRecorderStatus();
    if (ok) {
      QTimer::singleShot(350, self, [self] { if (self) self->refreshRecorderStatus(); });
      QTimer::singleShot(1100, self, [self] { if (self) self->refreshRecorderStatus(); });
    }
  };
  connect(proc, &QProcess::finished, this, [proc, complete](int code, QProcess::ExitStatus status) {
    if (status == QProcess::NormalExit && code == 0) {
      complete(true, {});
      return;
    }
    const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
    complete(false, err.isEmpty()
                        ? QStringLiteral("Could not start Omakade's background service.")
                        : QStringLiteral("Could not start Omakade's background service: %1").arg(err));
  });
  connect(proc, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError) {
    complete(false, QStringLiteral("Could not run systemctl to start Omakade's background service."));
  });
  connect(timer, &QTimer::timeout, proc, [proc, complete] {
    proc->kill();
    complete(false, QStringLiteral("Starting Omakade's background service timed out."));
  });
  timer->start(5000);
  proc->start(QStringLiteral("systemctl"),
              {QStringLiteral("--user"), QStringLiteral("enable"), QStringLiteral("--now"),
               QStringLiteral("omakade-sessiond.service")});
}

void PlaySessionStore::refreshRecorderStatus() {
  const bool running = recorderOwnsDatabase(m_databasePath);
  if (running != m_recorderRunning) {
    m_recorderRunning = running;
    emit recorderStatusChanged();
  }
  // The journal is readable without the recorder running, so the interface can show a full or
  // damaged recovery file persistently rather than only through a transient toast. The probe
  // never modifies the file, and its full flag includes the byte cap so a journal full by size
  // still raises the warning.
  const SessionJournal::Status status =
      SessionJournal::status(m_databasePath + QStringLiteral(".journal"));
  const bool warning = status.corrupt || status.full;
  const int display = status.corrupt ? 0 : status.pending;
  if (display != m_journalPending || warning != m_journalWarning) {
    m_journalPending = display;
    m_journalWarning = warning;
    emit journalStatusChanged();
  }
}

QVariantList PlaySessionStore::historyForPaths(const QStringList& gamePaths, int limit, int offset) const {
  QVariantList history;
  if (!m_valid) return history;

  QStringList paths;
  for (const QString& path : gamePaths) {
    const QString clean = path.trimmed();
    if (!clean.isEmpty() && clean.size() <= 4096 && !paths.contains(clean)) paths.append(clean);
    if (paths.size() == 32) break;
  }
  if (paths.isEmpty()) return history;

  QStringList placeholders;
  for (qsizetype index = 0; index < paths.size(); ++index) placeholders.append("?");
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral(
                    "SELECT source, started_at, ended_at, seconds, session_key FROM play_sessions "
                    "WHERE game_path IN (%1) ORDER BY started_at DESC, id DESC LIMIT ? OFFSET ?")
                    .arg(placeholders.join(',')));
  for (const QString& path : paths) query.addBindValue(path);
  query.addBindValue(qBound(1, limit, 20));
  query.addBindValue(qMax(0, offset));
  if (!query.exec()) return history;

  while (query.next()) {
    const qint64 endedAt = query.value(2).toLongLong();
    history.append(QVariantMap{{"sessionKey", query.value(4).toString()},
                               {"source", query.value(0).toString()},
                               {"startedAt", query.value(1).toLongLong()},
                               {"endedAt", endedAt},
                               {"seconds", query.value(3).toLongLong()},
                               {"active", endedAt == 0}});
  }
  return history;
}

QString PlaySessionStore::attributionSummary() const {
  return QStringLiteral(
      "Installed Steam games are recognized by the app id Steam starts them with. "
      "Verified live-game evidence: Dolphin and PCSX2. Command-line and window-title evidence: "
      "RetroArch, RPCS3, PPSSPP, melonDS, Cemu, shadPS4, Ryujinx, Lichii and Xenia. PPSSPP, melonDS and "
      "RetroArch cannot prove which game their own file picker loaded; those loads need a "
      "resolving window title.");
}

bool PlaySessionStore::deleteSession(const QString& sessionKey, const QStringList& gamePaths) {
  if (!m_valid || sessionKey.trimmed().isEmpty()) {
    return false;
  }
  // The row must still belong to the game the view is showing. That keeps a
  // stale menu from removing a session after the recorder moved on.
  const SessionDatabase::SessionRow row = SessionDatabase::sessionByKey(m_database, sessionKey);
  if (row.id <= 0 || row.endedAt <= 0 || !gamePaths.contains(row.gamePath)) {
    return false;
  }
  if (!SessionDatabase::deleteSession(m_database, sessionKey)) {
    return false;
  }
  // refresh() recomputes tracked totals; historyChanged tells the view even when
  // the deleted row held no seconds.
  refresh();
  ++m_historyRevision;
  emit historyChanged();
  return true;
}

int PlaySessionStore::deleteHistoryForPaths(const QStringList& gamePaths) {
  if (!m_valid) {
    return -1;
  }
  // Every path the caller asked for is cleared, without the read path's cap: the
  // view offers to remove a game's whole history, and quietly leaving rows behind
  // because the game has many install paths would be a lie about what it did.
  const int removed = SessionDatabase::deleteSessionsForPaths(m_database, gamePaths, -1);
  if (removed < 0) {
    return -1;
  }
  if (removed > 0) {
    refresh();
    ++m_historyRevision;
    emit historyChanged();
  }
  return removed;
}

void PlaySessionStore::setLiveSnapshotPath(const QString& path, bool verifyDaemonExe) {
  m_liveSnapshotPath = path;
  m_verifyLiveDaemon = verifyDaemonExe;
  refreshNowPlaying();
}

void PlaySessionStore::refreshNowPlaying() {
  QVariantList rows;
  QSet<QString> seenKeys;

  const auto appendEntry = [&](qint64 pid, qint64 procStart, const QString& gamePath,
                               const QString& source, const QString& name, qint64 startedAt,
                               qint64 elapsedSeconds, bool titled) {
    const QString key = stopKeyFor(pid, procStart, gamePath);
    if (seenKeys.contains(key)) return;
    seenKeys.insert(key);
    const auto pending = m_pendingStops.constFind(key);
    const bool stopping = pending != m_pendingStops.cend();
    rows.append(QVariantMap{
        {QStringLiteral("path"), gamePath},
        {QStringLiteral("name"), name},
        {QStringLiteral("source"), source},
        {QStringLiteral("pid"), pid},
        {QStringLiteral("procStart"), procStart},
        {QStringLiteral("startedAt"), startedAt},
        {QStringLiteral("elapsedSeconds"), elapsedSeconds},
        {QStringLiteral("stopping"), stopping},
        // An Xodus Nexus or Epic session records one process of the game's prefix, which can
        // be a bootstrap the game outlives, and a Steam session records Steam's reaper
        // rather than the game under it. The library and the guide stop those whole.
        {QStringLiteral("stoppable"),
         !titled && source != QStringLiteral("Xodus Nexus") && source != EpicGames::kSource &&
             source != ProcessMatcher::kSteamSource &&
             !LauncherInstalls::usesExternalStopper(source)},
        {QStringLiteral("fromWindowTitle"), titled},
        {QStringLiteral("forceReady"),
         stopping && pending->deadline > 0 && m_stopClock.elapsed() >= pending->deadline},
    });
  };

  // Authoritative live snapshot from omakade-sessiond first: keeps Now Playing and Stop
  // working even when playtime history recording is off or SQLite storage is unavailable.
  QSet<QString> seenLiveIdentity;
  const auto liveIdentityKey = [](qint64 pid, const QString& source, const QString& path) {
    return QStringLiteral("%1|%2|%3").arg(pid).arg(source, path);
  };
  const QVector<LiveSessions::Entry> live =
      LiveSessions::readSnapshot(m_liveSnapshotPath, m_verifyLiveDaemon);
  for (const LiveSessions::Entry& entry : live) {
    const bool titled = entry.fromWindowTitle || entry.procStart <= 0;
    const QString title =
        !entry.name.isEmpty()
            ? entry.name
            : (m_valid ? SteamInstalls::sessionTitle(m_database, entry.source, entry.gamePath)
                       : QFileInfo(entry.gamePath).completeBaseName());
    seenLiveIdentity.insert(liveIdentityKey(entry.pid, entry.source, entry.gamePath));
    appendEntry(entry.pid, entry.procStart, entry.gamePath, entry.source, title, entry.startedAt,
                entry.elapsedSeconds, titled);
  }

  if (m_valid) {
    const QVector<SessionDatabase::SessionRow> open = SessionDatabase::openSessions(m_database);
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const SessionDatabase::SessionRow& session : open) {
      const bool titled = session.procStart <= 0;
      // When title attribution becomes verified, SessionRecorder keeps the DB row with
      // procStart=-1 while LiveSessions publishes the positive procStart. Suppress the
      // unverified DB duplicate when the live snapshot already represents the same play.
      if (titled &&
          seenLiveIdentity.contains(liveIdentityKey(session.pid, session.source, session.gamePath))) {
        continue;
      }
      const bool alive = titled ? ProcFs::processRunning(session.pid)
                                : ProcFs::processAlive(session.pid, session.procStart);
      if (!alive) {
        continue;
      }
      const qint64 sinceFlush =
          session.heartbeatAt > 0 ? qMax<qint64>(0, now - session.heartbeatAt)
                                  : qMax<qint64>(0, now - session.startedAt);
      appendEntry(session.pid, session.procStart, session.gamePath, session.source,
                  SteamInstalls::sessionTitle(m_database, session.source, session.gamePath),
                  session.startedAt, session.seconds + sinceFlush, titled);
    }
  }

  for (auto attempt = m_pendingStops.begin(); attempt != m_pendingStops.end();) {
    attempt = seenKeys.contains(attempt.key()) ? std::next(attempt) : m_pendingStops.erase(attempt);
  }
  if (m_nowPlayingTimer != nullptr) {
    m_nowPlayingTimer->setInterval(rows.isEmpty() ? kNowPlayingIdleIntervalMs
                                                  : kNowPlayingActiveIntervalMs);
  }
  if (rows == m_nowPlaying) {
    return;
  }
  m_nowPlaying = rows;
  emit nowPlayingChanged();
}

bool PlaySessionStore::trackedSessionOpen(qint64 pid, qint64 procStart) {
  // A session recorded from a window title has no verified process identity, so
  // it is never a stop candidate.
  if (pid <= 0 || procStart <= 0) {
    return false;
  }
  const QVector<LiveSessions::Entry> live =
      LiveSessions::readSnapshot(m_liveSnapshotPath, m_verifyLiveDaemon);
  if (std::any_of(live.cbegin(), live.cend(), [pid, procStart](const LiveSessions::Entry& entry) {
        return !entry.fromWindowTitle && entry.pid == pid && entry.procStart == procStart;
      })) {
    return true;
  }
  if (!m_valid) return false;
  const QVector<SessionDatabase::SessionRow> open = SessionDatabase::openSessions(m_database);
  return std::any_of(open.cbegin(), open.cend(), [pid, procStart](const SessionDatabase::SessionRow& session) {
    return session.pid == pid && session.procStart == procStart;
  });
}

QString PlaySessionStore::gamePathFor(qint64 pid, qint64 procStart) {
  if (pid <= 0 || procStart <= 0) {
    return {};
  }
  const QVector<LiveSessions::Entry> live =
      LiveSessions::readSnapshot(m_liveSnapshotPath, m_verifyLiveDaemon);
  for (const LiveSessions::Entry& entry : live) {
    if (!entry.fromWindowTitle && entry.pid == pid && entry.procStart == procStart) {
      return entry.gamePath;
    }
  }
  if (!m_valid) return {};
  for (const SessionDatabase::SessionRow& session : SessionDatabase::openSessions(m_database)) {
    if (session.pid == pid && session.procStart == procStart) {
      return session.gamePath;
    }
  }
  return {};
}

bool PlaySessionStore::stopSession(qint64 pid, qint64 procStart) {
  // Only a game the recorder is tracking right now can be stopped from here.
  if (!trackedSessionOpen(pid, procStart)) {
    return false;
  }
  const SessionStopper::Result result =
      SessionStopper::terminate(pid, procStart, ProcFs::processAlive, ProcFs::sendSignal);
  if (result == SessionStopper::Result::Signalled) {
    m_pendingStops.insert(
        stopKeyFor(pid, procStart, gamePathFor(pid, procStart)),
        StopAttempt{procStart, m_stopClock.elapsed() + m_stopGraceMs});
  } else {
    m_pendingStops.remove(stopKeyFor(pid, procStart, gamePathFor(pid, procStart)));
  }
  refreshNowPlaying();
  return result == SessionStopper::Result::Signalled;
}

bool PlaySessionStore::forceStopSession(qint64 pid, qint64 procStart) {
  if (!trackedSessionOpen(pid, procStart)) {
    return false;
  }
  const SessionStopper::Result result =
      SessionStopper::forceKill(pid, procStart, ProcFs::processAlive, ProcFs::sendSignal);
  if (result != SessionStopper::Result::Signalled) {
    m_pendingStops.remove(stopKeyFor(pid, procStart, gamePathFor(pid, procStart)));
  }
  refreshNowPlaying();
  return result == SessionStopper::Result::Signalled;
}

QString PlaySessionStore::provenance(const PlaySessionStore* store, const QString& path,
                                     qint64 importedSeconds) {
  const QString imported = importedSeconds < 0
      ? QStringLiteral("No imported emulator playtime")
      : QStringLiteral("Imported from emulator: %1").arg(GameRoles::formatPlaytime(importedSeconds));
  if (!store || !store->m_valid) return imported;
  return imported + QStringLiteral(" · Recorded by Omakade: %1%2")
      .arg(GameRoles::formatPlaytime(store->m_trackedSeconds.value(path, 0)),
           store->enabled() ? QString{} : QStringLiteral(" (not applied while recording is off)"));
}

bool PlaySessionStore::enabled() const { return m_enabled; }

void PlaySessionStore::setEnabled(bool value) {
  if (m_enabled == value) {
    return;
  }
  m_enabled = value;
  emit enabledChanged();
  refresh();
  emit totalsChanged();
}

void PlaySessionStore::observeImportedPlaytime(const QString& gamePath, qint64 importedSeconds) {
  if (!m_valid || !m_enabled || gamePath.isEmpty()) {
    return;
  }
  // Every observation goes through observeImport: it captures the first sighting
  // and advances the watermark when the counter later moves. Re-observing a figure
  // that has not changed does no database work at all, so a rescan over a whole
  // library stays cheap.
  const SessionDatabase::ImportWatermark watermark =
      SessionDatabase::observeImport(m_database, gamePath, importedSeconds,
                                     QDateTime::currentSecsSinceEpoch());
  m_watermarks.insert(gamePath, watermark);
  m_baselines.insert(gamePath, watermark.baselineSeconds);
}

qint64 PlaySessionStore::displaySeconds(const QString& gamePath, qint64 importedSeconds) const {
  if (!m_valid || !m_enabled || gamePath.isEmpty()) {
    return importedSeconds;
  }
  return SessionDatabase::reconcileImportedAndTracked(
      importedSeconds, m_baselines.value(gamePath, 0), m_trackedSeconds.value(gamePath, 0),
      m_watermarks.value(gamePath));
}

qint64 PlaySessionStore::sessionLastPlayed(const QString& gamePath) const {
  if (!m_valid || !m_enabled || gamePath.isEmpty()) {
    return 0;
  }
  return m_lastPlayed.value(gamePath, 0);
}

qint64 PlaySessionStore::merge(qint64 importedSeconds, qint64 baselineSeconds,
                               qint64 trackedSeconds) {
  // The static helper has no watermark to consult, so it reproduces the rule's
  // conservative half: recorded time can only add to, never subtract from, the
  // imported figure. The store's own displaySeconds uses the watermark-aware form.
  return SessionDatabase::reconcileImportedAndTracked(importedSeconds, baselineSeconds,
                                                      trackedSeconds,
                                                      SessionDatabase::ImportWatermark{});
}

qint64 PlaySessionStore::displayedSeconds(const PlaySessionStore* store, const QString& gamePath,
                                          qint64 importedSeconds) {
  return store == nullptr ? importedSeconds : store->displaySeconds(gamePath, importedSeconds);
}

qint64 PlaySessionStore::displayedLastPlayed(const PlaySessionStore* store, const QString& gamePath,
                                             qint64 importedLastPlayed) {
  return store == nullptr ? importedLastPlayed
                          : qMax(importedLastPlayed, store->sessionLastPlayed(gamePath));
}

void PlaySessionStore::refresh() {
  refreshRecorderStatus();
  if (!m_valid) {
    return;
  }
  m_baselines = SessionDatabase::baselinesByPath(m_database);
  m_watermarks = SessionDatabase::importWatermarksByPath(m_database);
  auto stats = SessionDatabase::playStatsByPath(m_database);
  if (stats.trackedSeconds == m_trackedSeconds && stats.lastPlayed == m_lastPlayed)
    return;
  m_trackedSeconds.swap(stats.trackedSeconds);
  m_lastPlayed.swap(stats.lastPlayed);
  ++m_revision;
  emit totalsChanged();
}
