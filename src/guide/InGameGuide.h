#pragma once

#include "guide/GuideInput.h"
#include "guide/GuideArt.h"
#include "guide/GuideActions.h"
#include "gamemode/GameModePorts.h"
#include "guide/GuidePlugin.h"
#include "guide/PauseSafety.h"
#include "guide/PlayModes.h"
#include <QJsonArray>
#include <QPointer>
#include <QLocalSocket>
#include <QJsonObject>
#include <QLocalServer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQueue>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class GameModeSession;
class GameLauncher;
class HyprlandGameModeCompositor;
class PlaySessionStore;
class QSqlDatabase;
class UnifiedGameModel;

class InGameGuide final : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool opened READ opened NOTIFY changed)
  Q_PROPERTY(bool available READ available CONSTANT)
public:
  struct HostCallbacks {
    std::function<QVariantList()> trackedGames;
    std::function<QVariantMap(const QVariantMap& chosen)> lookupMetadata;
    std::function<QString()> sessionOutputName;
    std::function<bool()> gameModeParked;
    std::function<bool(const QString& address)> focusWindow;
  };
  InGameGuide(PlaySessionStore* sessions, HostCallbacks host, bool enabled, QObject* parent = nullptr);
  InGameGuide(PlaySessionStore* sessions, UnifiedGameModel* library, GameModeSession* gameMode,
              HyprlandGameModeCompositor* compositor, GameLauncher* launcher, bool enabled, QObject* parent = nullptr);
  ~InGameGuide() override;
  bool opened() const { return m_opened; }
  bool showing() const { return m_opened || m_opening; }
  // Milliseconds since the guide was summoned, or 0 when no summon is timed.
  qint64 summonElapsedMs() const { return m_summonClock.isValid() ? m_summonClock.elapsed() : 0; }
  bool gameModeParked() const { return m_context.value("gameModeParked").toBool(); }
  bool available() const { return m_enabled; }
  bool hasGame();
  void prepare() { refreshGame(); }
  void setSnapshot(const QVariantMap& session, const QVariantMap& metadata, const QString& output,
                   const GameModeWindow& window = {});
  // The guide plugin is installed and enabled, so opening the guide can show something.
  // Without it the shortcut and controller button keep their Game Mode behavior.
  Q_INVOKABLE bool usable() const { return m_enabled && GuidePlugin::usable(m_pluginPaths); }
  void setPluginPaths(const GuidePlugin::Paths& paths) { m_pluginPaths = paths; }
  // With fallback, a guide the shell cannot show emits summonFailed so the caller can do
  // what the shortcut did before the guide.
  Q_INVOKABLE bool toggle(const QString& node = {}, bool fallback = false);
  Q_INVOKABLE void close();
  // Only enabled explicitly in isolated acceptance runs, through the authenticated socket.
  void setInjectedInputEnabled(bool enabled);
  void setDesktopEnvironment(const QProcessEnvironment& environment) { m_environment = environment; }
  void setContext(const QJsonObject& context);
  // The guide's Desktop parked this game and it is still parked: Home should come back to it.
  bool returnPending() const;
  // Game Mode has resumed after the guide's Desktop: put the game in front of the library,
  // the way closing the guide does, then open the guide over it.
  void reopen(const QString& node);
  void setAchievementDatabase(const QString& path) { m_achievementDatabase = path; }
  void invalidateAchievements();
  // {seconds} while Omakade's replay buffer runs for the game, which adds the Clip tile.
  void setHighlights(const QJsonObject& status);
  // Ask status from AskService: {agent, state, mode, text, started, at, lookup, shots}.
  void setAsk(const QJsonObject& status);
  // A short message on the open card, such as a clip's result. Nothing when it is closed.
  void notice(const QString& title, const QString& detail = {}) { if (m_opened) toast(title, detail); }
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
  // Shared tiered identity resolver (exact ID -> unique install/ROM path -> unique Wine prefix)
  // used by both the Guide Notes reader and Save to Notes writer so they always agree.
  static LibraryNoteResolveResult resolveLibraryNoteIdentity(QSqlDatabase& db,
                                                             const QString& source,
                                                             const QString& runner,
                                                             const QString& appId,
                                                             const QString& sessionPath = {},
                                                             const QString& winePrefix = {});
signals:
  void changed();
  // The shell could not show the guide. The game is already resumed and the pads released.
  void summonFailed();
  // Desktop was chosen in a Game Mode session: park it exactly as Home did in 1.15.
  void desktopRequested();
  // Clip was chosen. openMs is how long ago the guide was summoned, so the clip can end
  // where the game did rather than on the card.
  void highlightRequested(qint64 openMs);
  // "What now?", follow-up, or "Look it up" in the guide card.
  void askRequested(const QString& mode, const QString& image, const QString& question);
  void askClearRequested();
  void askSaveNoteRequested(const QString& text, const QVariantMap& session, const QVariantMap& metadata);
  // A screenshot taken from the guide card was saved to path.
  void screenshotSaved(const QString& path, const QVariantMap& session, const QVariantMap& metadata);
  // The pinned game exited while the guide was open.
  void gameExited();
private:
  friend class InGameGuideTests;
  friend class ResidentGuideTests;
  void refreshGame();
  QJsonObject payload(bool includeFull = true) const;
  // unlessOnline is for a pause nobody asked for just now: the guard first checks that the
  // game has no live connection, and leaves it running when it has.
  bool setPaused(bool paused, bool unlessOnline = false);
  PauseSafety::PlayMode playMode(const QVariantMap& session, const QVariantMap& metadata);
  void updatePlayMode();
  void stopGuard();
  void poll();
  void shell(const QStringList& arguments, std::function<void(bool, QByteArray)> done = {});
  void runShellCommand();
  void message(const QJsonObject& message);
  void send(const QJsonObject& message);
  void toast(const QString& title, const QString& detail = {});
  void finishClose(bool hide);
  void restoreWindow(std::function<void(bool)> done);
  // Quit and force quit for a game followed by its window: both close the window, and
  // nothing is ever signalled.
  void quitWindow(bool force);
  // Steam reads the controllers itself, so it sees the Home press that opens the guide. With
  // its Guide Button Chords on, the default, it opens its overlay in the paused game, which
  // shows on resume. Omakade cannot take that press back, so it says once per game how to
  // turn them off.
  static bool steamGuideChords(const QStringList& steamRoots);
  void hintSteamChords();
  void notifySteamChords();
  QString m_chordHintGame;
  int m_chordReads = 0; // Finished reads, for the tests.
  bool m_chordHintPending = false;
  // Empty means the usual Steam folders.
  QStringList m_steamRoots;
  QProcessEnvironment m_environment = QProcessEnvironment::systemEnvironment();
  // The combo that opens RetroArch's menu, when the game is a RetroArch Omakade started.
  QString m_retroArchCombo;
  QJsonObject m_context, m_lastPayload;
  QVariantMap m_returnTo;
  PlaySessionStore* m_sessions = nullptr;
  HostCallbacks m_host;
  bool m_enabled = false, m_opened = false, m_opening = false, m_paused = false;
  bool m_restoreFocus = true, m_returnParked = false;
  bool m_pauseWhileOpen = false, m_injectedInput = false, m_polling = false;
  QVariantMap m_session, m_metadata, m_quitSession;
  QString m_output, m_family = "keyboard", m_token, m_socketPath;
  GuideInput m_input;
  GuideArt m_art;
  struct AchievementSnapshot {
    int total = 0;
    int unlocked = 0;
    QJsonArray items;
  };
  QString m_achievementDatabase;
  static AchievementSnapshot achievementSnapshot(const QString& appId, const QString& path);
  static QString gameNoteFor(const QString& source, const QString& runner, const QString& appId,
                             const QString& path, const QString& sessionPath = {},
                             const QString& winePrefix = {});
  static QJsonArray achievementItems(const QString& appId, const QString& path);
  GameModeWindow gameWindow(const QVariantMap& session) const;
  int m_testPadWriter = -1;
  QPointer<QProcess> m_guard;
  QPointer<QProcess> m_stoppingGuard;
  bool m_pendingPause = false, m_pauseUnlessOnline = false;
  // Found connected when the guide opened, so it was left running this time.
  bool m_onlineNow = false;
  PauseSafety::PlayMode m_playMode = PauseSafety::PlayMode::Unknown;
  PlayModes m_playModes;
  bool m_persistPauseOnSuccess = false;
  QString m_anrToken;
  QJsonArray m_guardPins;
  QElapsedTimer m_summonClock;
  bool m_refreshing = false;
  GameModeWindow m_window;
  QJsonArray m_achievements;
  int m_achievementsTotal = 0;
  int m_achievementsUnlocked = 0;
  QString m_note;
  QString m_noteKey;
  QString m_achievementStamp;
  QJsonObject m_highlights;
  QJsonObject m_ask;
  QString m_achievementKey;
  void cacheAchievements();
  GuideActions::Tree m_resumeTree, m_quitTree;
  QPointer<QLocalSocket> m_peer;
  QString m_grabWarning;
  GuidePlugin::Paths m_pluginPaths;
  bool m_forceReady = false;
  int m_quitPollMs = 200;
  QLocalServer m_server;
  QTimer m_poll;
  struct Command { QStringList arguments; std::function<void(bool, QByteArray)> done; };
  QQueue<Command> m_commands;
  bool m_shellRunning = false;
};
