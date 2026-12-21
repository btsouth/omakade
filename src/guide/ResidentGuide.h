#pragma once
#include "ask/AskService.h"
#include "guide/InGameGuide.h"
#include "highlights/HighlightService.h"
#include "tracking/LiveSessions.h"
#include "tracking/ProcFs.h"
#include <QLocalServer>
#include <QHash>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

// Constructed inside sessiond's dedicated guide thread. No library, GUI or QML engine.
class ResidentGuide final : public QObject {
  Q_OBJECT
public:
  explicit ResidentGuide(std::shared_ptr<LiveSessions::Store> liveSessions = {}, QObject* parent = nullptr);
  void refresh();

  // What the guide reads of a window's process: its start time, the program Wine shows
  // it running and its Wine prefix. Nothing else of its environment.
  struct WindowProcess {
    qint64 procStart = -1;
    QString program;
    QString winePrefix;
  };
  using WindowProcessLookup = std::function<std::optional<WindowProcess>(qint64 pid)>;
  // Xodus Nexus starts a game outside the process Omakade launched, in a Wine prefix of the
  // game's own. A published session carrying that prefix is the game whose window runs in
  // it, the focused one first; Wine's own programs are never the game. Returns the session
  // with the game's process in place of the launcher's, or an empty map.
  [[nodiscard]] static QVariantMap prefixSession(const QJsonArray& published, const QJsonArray& clients,
                                                 qint64 focusedPid, const WindowProcessLookup& lookup);
  [[nodiscard]] static std::optional<WindowProcess> readWindowProcess(qint64 pid);
  using ProcessCheck = std::function<bool(qint64 pid, qint64 procStart)>;
  // The process-tracked session the guide follows, among the published and recorded ones: the
  // one owning the focused window, then a game in a prefix of its own (whose first program may
  // own no window, as an Epic bootstrap), then any with a window. A launcher's own process is
  // never matched by pid, so Quit can never close a launcher. With `parents` (pid to parent
  // pid, from one process snapshot), a session running a few processes under a window's
  // process, as a game inside Gamescope runs under Gamescope's window, matches after the
  // focused window's own and the prefix ones, and behind another window after the exact ones.
  [[nodiscard]] static QVariantMap processSession(const QVariantList& candidates,
                                                  const QJsonArray& clients, qint64 focusedPid,
                                                  const WindowProcessLookup& lookup,
                                                  const ProcessCheck& alive,
                                                  const std::function<bool(qint64)>& launcher,
                                                  const QHash<qint64, qint64>& parents = {},
                                                  const std::function<bool(qint64)>& wrapper = &ResidentGuide::isWrapperPid);
  [[nodiscard]] static bool isLauncherPid(qint64 pid);
  [[nodiscard]] static bool isWrapperPid(qint64 pid);
  // A published game followed by its window, such as Game Vibes, whose window is open:
  // matched by its address and class, never by a process. With `focusedOnly`, only when its
  // window is the active one. Empty when none is.
  [[nodiscard]] static QVariantMap windowSession(const QJsonArray& published, const QJsonArray& clients,
                                                 const QJsonObject& active, bool focusedOnly);
signals:
  void snapshotReady();
private:
  InGameGuide m_guide;
  // Omakade's replay buffer, following the same game as the guide. Absent without the guide.
  std::unique_ptr<HighlightService> m_highlights;
  // Optional AI helper ("What now?"), strictly opt-in via ask = true in config.toml.
  std::unique_ptr<AskService> m_ask;
  // Serializes all ask_history DB operations (load, insert+prune, clear, purge) so Clear/Purge
  // can never race with an in-flight Insert.
  QThreadPool m_askHistoryPool;
  // In-process live sessions updated by sessiond's poller even when history recording is off.
  std::shared_ptr<LiveSessions::Store> m_liveSessions;
  QLocalServer m_control;
  QTimer m_refresh, m_debounce, m_reconnect;
  QLocalSocket m_events;
  QByteArray m_eventBuffer;
  QProcessEnvironment m_environment = QProcessEnvironment::systemEnvironment();
  bool m_resolving = false, m_refreshPending = false;
  std::shared_ptr<GuidePlugin::RetryState> m_provisionRetry = std::make_shared<GuidePlugin::RetryState>();
  std::shared_ptr<std::atomic_uint> m_desktopGeneration = std::make_shared<std::atomic_uint>(0);
  void connectEvents();
  QJsonArray m_published;
  // Home after the guide's Desktop: the pad to reopen the guide with once Game Mode is back.
  QString m_reopenNode;
  QElapsedTimer m_reopenClock;
  int m_refreshGeneration = 0;
  bool m_refreshing = false, m_ready = false, m_locked = false, m_provisioned = false, m_provisioning = false;
  // The game is the focused window, so it is in view even while Game Mode is parked.
  bool m_gameFocused = false;
  QJsonObject command(const QJsonObject& command);
  void enqueueAskHistoryPurge();
  void fallback();
  // Runs the omakade command line in the desktop session, outside this service.
  void launch(const QString& argument);
};
