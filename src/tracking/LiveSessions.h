#pragma once

#include "tracking/ProcessMatcher.h"

#include <QHash>
#include <QMutex>
#include <QString>
#include <QVector>

#include <functional>

// Authoritative live-session state shared between omakade-sessiond's main poll loop,
// its in-process ResidentGuide thread, and the Omakade UI (PlaySessionStore).
//
// Separating live detection from SessionRecorder lets the in-game guide, Now Playing,
// Stop, Highlights, and opt-in Discord status follow running games even when playtime
// history recording is turned off or database storage is temporarily unavailable, while
// writing zero rows to SQLite and zero bytes to the session journal.
namespace LiveSessions {

struct Entry {
  qint64 pid = 0;
  qint64 procStart = -1;
  QString gamePath;
  QString source;
  QString name;
  qint64 startedAt = 0;
  qint64 elapsedSeconds = 0;
  bool paused = false;
  bool fromWindowTitle = false;
  QString winePrefix;

  [[nodiscard]] bool sameIdentity(const Entry& other) const {
    return pid == other.pid && procStart == other.procStart && gamePath == other.gamePath &&
           source == other.source && fromWindowTitle == other.fromWindowTitle &&
           paused == other.paused && winePrefix == other.winePrefix && name == other.name;
  }
};

// User-private runtime snapshot path ($XDG_RUNTIME_DIR/omakade/live-sessions.json).
[[nodiscard]] QString defaultSnapshotPath();

// Reads and validates a live-session snapshot written by omakade-sessiond. Returns empty
// if the file is absent, malformed, owned by a dead process, or (when verifyDaemonExe is
// true) not owned by a live omakade-sessiond running under the current user.
[[nodiscard]] QVector<Entry> readSnapshot(const QString& path = defaultSnapshotPath(),
                                          bool verifyDaemonExe = true);

// Thread-safe holder shared in-process between sessiond's poller and ResidentGuide, with
// atomic 0600 runtime-snapshot publishing for the Omakade UI.
class Store final {
public:
  explicit Store(QString snapshotPath = defaultSnapshotPath());
  ~Store();

  // Updates in-memory live sessions and publishes the runtime snapshot when identities
  // change or elapsed time advances past the publish interval. Removes the file when empty.
  void setEntries(const QVector<Entry>& entries, qint64 nowWall);
  void clear();

  [[nodiscard]] QVector<Entry> entries() const;
  [[nodiscard]] QString snapshotPath() const { return m_snapshotPath; }

private:
  void writeSnapshot(const QVector<Entry>& entries, qint64 nowWall);
  void removeSnapshot();

  mutable QMutex m_mutex;
  QVector<Entry> m_entries;
  QString m_snapshotPath;
  qint64 m_lastWriteWall = 0;
  bool m_hasFile = false;
};

// Lightweight in-memory live-session state machine driven by ProcessMatcher sightings.
// Never touches SQLite or the session journal.
class Tracker final {
public:
  explicit Tracker(std::function<qint64()> elapsedMs = {});

  void setPauseUnfocused(bool value) { m_pauseUnfocused = value; }

  using TitleResolver = std::function<QString(const QString& source, const QString& gamePath)>;
  using PrefixResolver = std::function<QString(const QString& source, const QString& gamePath)>;

  QVector<Entry> sync(const QVector<SessionMatch>& matches, qint64 nowWall,
                      const TitleResolver& titleFor = {},
                      const std::function<bool(qint64 pid)>& unfocused = {},
                      const PrefixResolver& prefixFor = {});

  [[nodiscard]] QVector<Entry> activeEntries() const;
  void clear();

private:
  struct Active {
    qint64 pid = 0;
    qint64 procStart = -1;
    QString gamePath;
    QString source;
    QString name;
    QString winePrefix;
    qint64 startedAt = 0;
    qint64 elapsedMs = 0;
    qint64 markMs = 0;
    bool paused = false;
    bool fromWindowTitle = false;
    int missedPolls = 0;
  };

  static QString keyFor(const SessionMatch& match);
  [[nodiscard]] Entry toEntry(const Active& active) const;

  std::function<qint64()> m_elapsedMs;
  bool m_pauseUnfocused = false;
  QHash<QString, Active> m_active;
  QVector<QString> m_order;
};

} // namespace LiveSessions
