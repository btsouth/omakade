#include "tracking/LiveSessions.h"

#include "tracking/PrivateStorage.h"
#include "tracking/ProcFs.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <unistd.h>

namespace LiveSessions {
namespace {
constexpr int kSnapshotVersion = 1;
constexpr qint64 kSnapshotRefreshSecs = 15;
constexpr int kTitleGracePolls = 2;

qint64 processStartTimeForPid(qint64 pid) {
  if (pid <= 0) return -1;
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  if (!stat.open(QIODevice::ReadOnly)) return -1;
  const QByteArray raw = stat.read(4096);
  const qsizetype closeParen = raw.lastIndexOf(')');
  if (closeParen < 0 || closeParen + 2 >= raw.size()) return -1;
  const QList<QByteArray> fields = raw.mid(closeParen + 2).simplified().split(' ');
  if (fields.size() < 20) return -1;
  bool ok = false;
  const qint64 start = fields.at(19).toLongLong(&ok);
  return ok && start >= 0 ? start : -1;
}

bool listsIdentical(const QVector<Entry>& a, const QVector<Entry>& b) {
  if (a.size() != b.size()) return false;
  for (qsizetype i = 0; i < a.size(); ++i) {
    if (!a.at(i).sameIdentity(b.at(i))) return false;
  }
  return true;
}

bool daemonMatchesExecutable(qint64 pid) {
  const QFileInfo procInfo(QStringLiteral("/proc/%1").arg(pid));
  if (procInfo.ownerId() != static_cast<uint>(::geteuid())) return false;
  QString exeName = QFileInfo(QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget()).fileName();
  if (exeName.endsWith(QStringLiteral(" (deleted)"))) {
    exeName.chop(10);
  }
  return exeName == QStringLiteral("omakade-sessiond");
}

} // namespace

QString defaultSnapshotPath() {
  const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
  if (runtime.isEmpty()) return {};
  return runtime + QStringLiteral("/omakade/live-sessions.json");
}

QVector<Entry> readSnapshot(const QString& path, bool verifyDaemonExe) {
  if (path.isEmpty()) return {};
  QFileInfo info(path);
  if (!info.exists() || info.isSymLink() || !info.isFile() || info.size() > 512 * 1024) return {};
  if (info.ownerId() != static_cast<uint>(::geteuid())) return {};

  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject()) return {};
  const QJsonObject root = doc.object();
  if (root.value(QStringLiteral("version")).toInt() != kSnapshotVersion) return {};

  const qint64 daemonPid = root.value(QStringLiteral("daemonPid")).toInteger();
  const qint64 daemonProcStart = root.value(QStringLiteral("daemonProcStart")).toInteger(-1);
  if (daemonPid <= 0 || daemonProcStart < 0 || !ProcFs::processAlive(daemonPid, daemonProcStart)) {
    return {};
  }
  if (verifyDaemonExe && !daemonMatchesExecutable(daemonPid)) return {};

  const qint64 updatedAt = root.value(QStringLiteral("updatedAt")).toInteger();
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  const qint64 drift = updatedAt > 0 ? qMax<qint64>(0, now - updatedAt) : 0;

  QVector<Entry> entries;
  const QJsonArray sessions = root.value(QStringLiteral("sessions")).toArray();
  entries.reserve(sessions.size());
  for (const QJsonValue& value : sessions) {
    if (!value.isObject()) continue;
    const QJsonObject obj = value.toObject();
    Entry entry;
    entry.pid = obj.value(QStringLiteral("pid")).toInteger();
    entry.procStart = obj.value(QStringLiteral("procStart")).toInteger(-1);
    entry.gamePath = obj.value(QStringLiteral("path")).toString();
    entry.source = obj.value(QStringLiteral("source")).toString();
    entry.name = obj.value(QStringLiteral("name")).toString();
    entry.startedAt = obj.value(QStringLiteral("startedAt")).toInteger();
    entry.paused = obj.value(QStringLiteral("paused")).toBool();
    entry.fromWindowTitle = obj.value(QStringLiteral("fromWindowTitle")).toBool();
    entry.winePrefix = obj.value(QStringLiteral("winePrefix")).toString();
    const qint64 baseElapsed = qMax<qint64>(0, obj.value(QStringLiteral("elapsedSeconds")).toInteger());
    entry.elapsedSeconds = entry.paused ? baseElapsed : baseElapsed + drift;
    if (entry.pid <= 0 || entry.gamePath.isEmpty() || entry.source.isEmpty()) continue;
    const bool alive = entry.fromWindowTitle || entry.procStart <= 0
                           ? ProcFs::processRunning(entry.pid)
                           : ProcFs::processAlive(entry.pid, entry.procStart);
    if (!alive) continue;
    entries.append(std::move(entry));
  }
  return entries;
}

Store::Store(QString snapshotPath) : m_snapshotPath(std::move(snapshotPath)) {}

Store::~Store() { clear(); }

void Store::setEntries(const QVector<Entry>& entries, qint64 nowWall) {
  bool identical = false;
  {
    QMutexLocker lock(&m_mutex);
    identical = listsIdentical(m_entries, entries);
    m_entries = entries;
  }
  if (entries.isEmpty()) {
    removeSnapshot();
    return;
  }
  if (!m_hasFile || !identical || nowWall - m_lastWriteWall >= kSnapshotRefreshSecs) {
    writeSnapshot(entries, nowWall);
  }
}

void Store::clear() {
  {
    QMutexLocker lock(&m_mutex);
    m_entries.clear();
  }
  removeSnapshot();
}

QVector<Entry> Store::entries() const {
  QMutexLocker lock(&m_mutex);
  return m_entries;
}

void Store::writeSnapshot(const QVector<Entry>& entries, qint64 nowWall) {
  if (m_snapshotPath.isEmpty()) return;
  const QString dirPath = QFileInfo(m_snapshotPath).absolutePath();
  if (!PrivateStorage::makeDirectory(dirPath)) return;

  QJsonArray array;
  for (const Entry& entry : entries) {
    QJsonObject obj{
        {QStringLiteral("pid"), entry.pid},
        {QStringLiteral("procStart"), entry.procStart},
        {QStringLiteral("path"), entry.gamePath},
        {QStringLiteral("source"), entry.source},
        {QStringLiteral("name"), entry.name},
        {QStringLiteral("startedAt"), entry.startedAt},
        {QStringLiteral("elapsedSeconds"), entry.elapsedSeconds},
        {QStringLiteral("paused"), entry.paused},
        {QStringLiteral("fromWindowTitle"), entry.fromWindowTitle},
    };
    if (!entry.winePrefix.isEmpty()) obj.insert(QStringLiteral("winePrefix"), entry.winePrefix);
    array.append(obj);
  }

  const qint64 selfPid = static_cast<qint64>(::getpid());
  const qint64 selfStart = processStartTimeForPid(selfPid);
  const QJsonObject root{
      {QStringLiteral("version"), kSnapshotVersion},
      {QStringLiteral("daemonPid"), selfPid},
      {QStringLiteral("daemonProcStart"), selfStart},
      {QStringLiteral("updatedAt"), nowWall},
      {QStringLiteral("sessions"), array},
  };

  QSaveFile file(m_snapshotPath);
  if (!file.open(QIODevice::WriteOnly)) return;
  file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
  if (file.write(bytes) != bytes.size()) {
    file.cancelWriting();
    return;
  }
  if (file.commit()) {
    PrivateStorage::restrictFile(m_snapshotPath);
    m_lastWriteWall = nowWall;
    m_hasFile = true;
  }
}

void Store::removeSnapshot() {
  if (m_snapshotPath.isEmpty()) return;
  if (m_hasFile || QFileInfo::exists(m_snapshotPath)) {
    QFile::remove(m_snapshotPath);
  }
  m_hasFile = false;
  m_lastWriteWall = 0;
}

Tracker::Tracker(std::function<qint64()> elapsedMs) : m_elapsedMs(std::move(elapsedMs)) {
  if (!m_elapsedMs) {
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    m_elapsedMs = [clock] { return clock->elapsed(); };
  }
}

QString Tracker::keyFor(const SessionMatch& match) {
  if (match.handsOver) {
    return QStringLiteral("game|%1|%2").arg(match.emulator, match.gamePath);
  }
  return QStringLiteral("%1|%2|%3|%4")
      .arg(match.pid)
      .arg(match.procStart)
      .arg(match.emulator, match.gamePath);
}

Entry Tracker::toEntry(const Active& active) const {
  Entry entry;
  entry.pid = active.pid;
  entry.procStart = active.procStart;
  entry.gamePath = active.gamePath;
  entry.source = active.source;
  entry.name = active.name;
  entry.winePrefix = active.winePrefix;
  entry.startedAt = active.startedAt;
  entry.elapsedSeconds = qMax<qint64>(0, active.elapsedMs / 1000);
  entry.paused = active.paused;
  entry.fromWindowTitle = active.fromWindowTitle;
  return entry;
}

QVector<Entry> Tracker::sync(const QVector<SessionMatch>& matches, qint64 nowWall,
                             const TitleResolver& titleFor,
                             const std::function<bool(qint64 pid)>& unfocused,
                             const PrefixResolver& prefixFor) {
  const qint64 nowMs = m_elapsedMs();
  QHash<QString, SessionMatch> seen;
  QSet<qint64> matchedPids;
  seen.reserve(matches.size());
  for (const SessionMatch& match : matches) {
    if (match.pid <= 0 || match.gamePath.isEmpty() || match.emulator.isEmpty()) continue;
    const QString key = keyFor(match);
    matchedPids.insert(match.pid);
    if (!seen.contains(key)) seen.insert(key, match);
  }

  // Promote a title-matched session in place when a verified process start time arrives
  // for the same process and game, matching SessionRecorder's adoption semantics so Now
  // Playing and Discord never show duplicates or reset elapsed time.
  for (auto seenIt = seen.cbegin(); seenIt != seen.cend(); ++seenIt) {
    const QString& key = seenIt.key();
    const SessionMatch& match = seenIt.value();
    if (match.procStart <= 0 || m_active.contains(key)) continue;
    for (auto candidate = m_active.begin(); candidate != m_active.end(); ++candidate) {
      if (!candidate->fromWindowTitle || candidate->pid != match.pid ||
          candidate->source != match.emulator || candidate->gamePath != match.gamePath) {
        continue;
      }
      const QString oldKey = candidate.key();
      Active adopted = std::move(candidate.value());
      m_active.erase(candidate);
      adopted.procStart = match.procStart;
      adopted.fromWindowTitle = false;
      adopted.missedPolls = 0;
      m_active.insert(key, std::move(adopted));
      const qsizetype idx = m_order.indexOf(oldKey);
      if (idx >= 0) {
        m_order[idx] = key;
      } else {
        m_order.append(key);
      }
      break;
    }
  }

  // Update existing sessions or drop disappeared ones.
  for (auto it = m_active.begin(); it != m_active.end();) {
    const auto found = seen.constFind(it.key());
    if (found != seen.cend()) {
      Active& session = it.value();
      const SessionMatch& match = found.value();
      const qint64 delta = qMax<qint64>(0, nowMs - session.markMs);
      if (!session.paused) session.elapsedMs += delta;
      session.markMs = nowMs;
      session.pid = match.pid;
      session.procStart = match.procStart;
      session.missedPolls = 0;
      session.paused = m_pauseUnfocused && unfocused && unfocused(session.pid);
      if (titleFor) {
        const QString title = titleFor(session.source, session.gamePath);
        if (!title.isEmpty()) session.name = title;
      }
      if (prefixFor && session.winePrefix.isEmpty()) {
        session.winePrefix = prefixFor(session.source, session.gamePath);
      }
      ++it;
    } else if (it.value().fromWindowTitle && it.value().missedPolls < kTitleGracePolls &&
               !matchedPids.contains(it.value().pid) && ProcFs::processRunning(it.value().pid)) {
      Active& session = it.value();
      ++session.missedPolls;
      const qint64 delta = qMax<qint64>(0, nowMs - session.markMs);
      if (!session.paused) session.elapsedMs += delta;
      session.markMs = nowMs;
      ++it;
    } else {
      m_order.removeAll(it.key());
      it = m_active.erase(it);
    }
  }

  // Open newly sighted sessions.
  for (const SessionMatch& match : matches) {
    if (match.pid <= 0 || match.gamePath.isEmpty() || match.emulator.isEmpty()) continue;
    const QString key = keyFor(match);
    if (m_active.contains(key)) continue;
    Active session;
    session.pid = match.pid;
    session.procStart = match.procStart;
    session.gamePath = match.gamePath;
    session.source = match.emulator;
    session.name = titleFor ? titleFor(session.source, session.gamePath) : QString{};
    session.winePrefix = prefixFor ? prefixFor(session.source, session.gamePath) : QString{};
    session.startedAt = nowWall;
    session.elapsedMs = 0;
    session.markMs = nowMs;
    session.paused = m_pauseUnfocused && unfocused && unfocused(session.pid);
    session.fromWindowTitle = ProcessMatcher::matchCameFromWindowTitle(match);
    m_active.insert(key, std::move(session));
    m_order.append(key);
  }

  return activeEntries();
}

QVector<Entry> Tracker::activeEntries() const {
  QVector<Entry> result;
  result.reserve(m_order.size());
  for (const QString& key : m_order) {
    const auto it = m_active.constFind(key);
    if (it != m_active.cend()) result.append(toEntry(it.value()));
  }
  return result;
}

void Tracker::clear() {
  m_active.clear();
  m_order.clear();
}

} // namespace LiveSessions
