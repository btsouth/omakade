#pragma once

#include "launch/GamingTools.h"
#include "launch/LaunchCommand.h"

#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QStringList>
#include <QTimer>
#include <QSqlDatabase>
#include <QVariantMap>

#include <functional>

class SaveBackups;

class GameLauncher final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
  Q_PROPERTY(bool gameRunning READ gameRunning NOTIFY gameRunningChanged)

public:
  explicit GameLauncher(QObject* parent = nullptr);
  ~GameLauncher() override;
  void setRommLibraryRoot(const QString& root) { m_rommRoot = root; }
  void setSetupDatabase(const QString& path);
  Q_INVOKABLE QVariantMap inspect(const QVariantMap& installation) const;
  Q_INVOKABLE QStringList setupOptions(const QVariantMap& installation) const;
  Q_INVOKABLE bool saveSetup(const QVariantMap& installation, const QString& mode,
                             const QString& core, bool flatpak, const QString& path);
  Q_INVOKABLE bool resetSetup(const QVariantMap& installation);
  bool restoreSetupSnapshot(const QVariantMap& installation, const QVariantMap& setup);
  Q_INVOKABLE void copyLaunchDetails(const QVariantMap& installation) const;
  QHash<QString,QVariantMap> setupOverrides() const { return m_setups; }
  QVariantMap setupOverride(const QVariantMap& installation) const {
    return m_setups.value(storedSetupKey(installation));
  }
  static bool contentAvailable(const QString& path, bool allowArchiveEntry = true);
  Q_INVOKABLE bool isEmulatorSource(const QString& source) const;
  [[nodiscard]] static bool isEmulatorSourceName(const QString& source);
  // Sources whose games Omakade starts with a stored command: manual games, Kyty games and
  // installed native ports.
  [[nodiscard]] static bool isDirectSourceName(const QString& source);
  // Sources whose games Omakade follows by their window, never by a process: Game Vibes,
  // whose window may belong to the user's own browser. Nothing of theirs is ever signalled.
  [[nodiscard]] static bool isWindowSessionSource(const QString& source);
  // Sources whose library entry carries the command Omakade runs: the direct sources and
  // the window session sources.
  [[nodiscard]] static bool storesLaunchCommand(const QString& source);
  [[nodiscard]] static QString routeForReview(const QVariantMap& installation);
  [[nodiscard]] static QString effectivePath(const QVariantMap& installation,
                                             const QVariantMap& setup);
  [[nodiscard]] static QString contentTypeRefusal(const QVariantMap& installation,
                                                  const QString& path);
  [[nodiscard]] QString effectivePath(const QVariantMap& installation) const;
  [[nodiscard]] static QVariantMap reviewPlan(const QVariantMap& installation,
                                              const QVariantMap& setup,
                                              const QString& rommRoot,
                                              bool preferStandaloneEmulators,
                                              bool contentAlreadyChecked = false);
  static QString setupKey(const QVariantMap& installation);

  [[nodiscard]] QString lastError() const;
  // True while a game process started by launch() is still alive. Games are started detached,
  // so this is polled from /proc rather than reported by QProcess.
  [[nodiscard]] bool gameRunning() const;
  // Every game Omakade follows. A process carries its pid and start time; a window session
  // carries kind "window", its window's address and class, and never a pid.
  [[nodiscard]] QVariantList trackedGames() const;
  // How long a window session waits for its window before the launch counts as failed, and
  // how often it reads the compositor's windows while one is followed.
  void setWindowSessionTimeout(int milliseconds) { m_windowTimeoutMs = milliseconds; }
  void setWindowPollInterval(int milliseconds) { m_windowTimer.setInterval(milliseconds); }
  // The process the last launch() started itself, or 0 when it handed off to another
  // client such as Steam, or started nothing.
  Q_INVOKABLE qint64 lastLaunchedPid() const { return m_lastLaunchedPid; }
  // Starts a detached process and follows it through gameRunning() until it exits.
  bool startTracked(const LaunchCommand& command, const QString& workingDirectory = {});
  // Games Omakade starts itself, whose own process is the game: emulators, manual games,
  // Kyty, native ports and GOG games run through Wine or Proton. Their output goes to a
  // log, and closing right after starting is reported. Launchers that hand the game off,
  // such as Steam, Heroic, Lutris or Faugus, are not. A manual game, Kyty game or port is
  // reported only when its entry starts a program, not a script or a wrapper such as env
  // or flatpak, and gives it no link, and no launch is reported while something it
  // started is still running.
  [[nodiscard]] static bool watchesEarlyExit(const QString& source);
  // Off when Omakade closes right after this launch: nothing would keep the log small.
  Q_INVOKABLE void setKeepLaunchLogs(bool keep) { m_keepLaunchLogs = keep; }
  [[nodiscard]] bool keepLaunchLogs() const { return m_keepLaunchLogs; }
  // Where a game's output is kept: one log per game under the state folder, appended at
  // each launch and cut to its newest part once it grows past kLaunchLogCap.
  [[nodiscard]] static QString launchLogDirectory();
  [[nodiscard]] static QString launchLogPath(const QString& source, const QString& appId);
  static constexpr qint64 kLaunchLogCap = 2 * 1024 * 1024;
  // Keeps the newest half of a log above the cap, from a line start. True when it cut.
  static bool trimLaunchLog(const QString& path, qint64 cap = kLaunchLogCap);
  Q_INVOKABLE bool openLaunchLog(const QString& path) const;
  // Cuts every game's log above the cap, including logs still written by something a
  // game left running after Omakade stopped following it. Returns how many it cut.
  static int trimLaunchLogs();
  // How soon after it starts a game's exit counts as closing right away.
  void setEarlyExitWindow(int milliseconds) { m_earlyExitWindowMs = milliseconds; }
  // The user is stopping this game, so its closing is not reported as closing right away.
  void forgetEarlyExit(const QString& source, const QString& appId);
  // Removes MangoHud settings and Gamescope stats files left by games that are no longer
  // running, such as after Omakade was closed during a game. Returns how many were removed.
  static int sweepStaleMangoConfigs();
  [[nodiscard]] static LaunchCommand lutrisCommand(const QString& id, bool flatpak);
  [[nodiscard]] static LaunchCommand heroicCommand(const QString& id, const QString& runner,
                                                   bool flatpak);
  [[nodiscard]] static LaunchCommand faugusCommand(const QString& id, bool flatpak);
  // Starts an Xodus Nexus game through the shortcut script its profile holds. Without an id
  // it opens Nexus itself.
  [[nodiscard]] static LaunchCommand xodusCommand(const QString& profileRoot,
                                                  const QString& id = {});
  // Hands a game to Epic's launcher through its own link. Without an app id it opens the
  // launcher itself. Invalid when the program or the id is.
  [[nodiscard]] static LaunchCommand epicCommand(const QString& launcherPath,
                                                 const QString& appId = {});
  [[nodiscard]] static LaunchCommand retroArchCommand(const QString& contentPath,
                                                      const QString& corePath, bool flatpak);
  [[nodiscard]] static LaunchCommand resolvedCartridgeCommand(const QString& contentPath,
                                                              const QString& corePath, bool flatpak,
                                                              bool preferStandalone,
                                                              const QString& standaloneExecutable = {},
                                                              const QString& mappedCorePath = {},
                                                              bool retroArchAvailable = true);
  // A declared library system wins; a shared extension alone is not a console identity.
  [[nodiscard]] static QString cartridgeSystem(const QString& contentPath, const QString& system = {});
  // Resolve without starting a process, for launch and read-only diagnostics.
  [[nodiscard]] LaunchCommand plannedCartridgeCommand(const QString& contentPath,
      const QString& corePath, bool flatpak, const QString& system, QString* error,
      QString* errorCategory = nullptr) const;
  [[nodiscard]] static LaunchCommand pcsx2Command(const QString& id, bool isElf, bool flatpak);
  [[nodiscard]] static LaunchCommand rpcs3Command(const QString& id,
                                                  const QString& launchTarget, bool flatpak);
  [[nodiscard]] static LaunchCommand ppssppCommand(const QString& path, bool flatpak);
  // PPSSPP's Flatpak sandbox mounts host files read-only, but its loader also probes write
  // access beside the content. Only sandbox-local files are therefore launchable.
  [[nodiscard]] static bool ppssppFlatpakCanLoad(const QString& path);
  [[nodiscard]] static LaunchCommand ryujinxCommand(const QString& id,
                                                    const QString& nativeExecutable,
                                                    const QString& flatpakAppId =
                                                        QStringLiteral("io.github.ryubing.Ryujinx"));
  [[nodiscard]] static LaunchCommand shadps4Command(const QString& path,
                                                    const QString& nativeExecutable,
                                                    const QString& flatpakAppId = {});
  [[nodiscard]] static LaunchCommand cemuCommand(const QString& path, bool flatpak);
  [[nodiscard]] static LaunchCommand melondsCommand(const QString& path, bool flatpak);
  [[nodiscard]] static LaunchCommand xeniaCommand(const QString& path);
  // Xenia's Linux build opens a GTK window on Wayland but only creates an XCB (X11) Vulkan
  // surface, so the swapchain never presents and the window hangs grey. This returns the
  // launch environment for a Wayland session, forcing X11 for the emulator. Existing values
  // in the base environment win, so a user override is respected.
  [[nodiscard]] static QProcessEnvironment xeniaLaunchEnvironment(const QProcessEnvironment& base,
                                                                  bool waylandSession);
  [[nodiscard]] static QString xeniaExecutable();
  // Starts the game fullscreen: "-g" names the game file and "-f" is Lichii's fullscreen switch.
  [[nodiscard]] static LaunchCommand lichiiCommand(const QString& path);
  // How Lichii itself is started, before any game arguments. It ships as an AppImage that
  // is rarely on PATH, so the desktop entry it installs is the fallback: its Exec line is
  // what the user actually runs, including a wrapper such as "env NAME=value" in front.
  // When the desktop entry is used, its working folder is written to workingDirectory.
  [[nodiscard]] static LaunchCommand lichiiLauncher(QString* workingDirectory = nullptr);
  [[nodiscard]] static LaunchCommand dolphinCommand(const QString& path, const QString& nativeExecutable,
                                                    bool flatpak);
  [[nodiscard]] static LaunchCommand battleNetCommand(const QString& id, const QString& prefix,
                                                      const QString& runner, bool flatpak);
  [[nodiscard]] static LaunchCommand gogCommand(const QString& id, const QString& installPath,
                                                const QString& winePrefix = {});
  Q_INVOKABLE bool launch(const QString& source, const QString& id, bool flatpak = false,
                          const QString& runner = {}, const QString& installPath = {},
                          const QString& launchTarget = {}, const QString& system = {});
  Q_INVOKABLE bool manage(const QString& source, const QString& id, bool flatpak = false,
                          const QString& runner = {}, const QString& launchTarget = {});
  Q_INVOKABLE bool install(const QString& source, const QString& id);
  void setPreferStandaloneEmulators(bool value);
  // Asked at each RetroArch launch: while Home opens the guide, RetroArch's menu moves
  // off that button.
  void setRetroArchHomeOwner(std::function<bool()> owner);
  void setSaveBackups(SaveBackups* backups) { m_saveBackups = backups; }
  // GameMode and the MangoHud overlay for games with no choice of their own.
  void setGameModeByDefault(bool on) { m_gameModeDefault = on; }
  void setMangoHudOverlayByDefault(bool on) { m_overlayDefault = on; }
  // The display Game Mode shows games on, empty outside Game Mode. Gamescope opens at its
  // size, or at the focused display's without one.
  void setDisplayOutput(std::function<QString()> output) { m_displayOutput = std::move(output); }
  // Reads `hyprctl -j monitors`.
  void setMonitorsReader(std::function<QByteArray()> reader) { m_monitorsReader = std::move(reader); }
  // A game's gaming tools for Launch Setup: who can add them ("omakade", "steam",
  // "launcher" or "none"), its own choices ("", "on" or "off") and Steam's launch options.
  Q_INVOKABLE QVariantMap gamingTools(const QVariantMap& installation) const;
  Q_INVOKABLE bool saveGamingTools(const QVariantMap& installation, const QString& gamemode,
                                   const QString& mangohud, const QString& gamescope);
  Q_INVOKABLE bool saveGamingToolsAdvanced(const QVariantMap& installation,
                                           const QVariantMap& options);
  Q_INVOKABLE void copySteamLaunchOptions(const QVariantMap& installation = {}) const;

signals:
  void lastErrorChanged();
  void setupChanged();
  void gamingToolsChanged();
  void gameRunningChanged();
  // Every time a game starts being tracked or a tracked one ends, not only when the first
  // starts or the last ends.
  void trackedGamesChanged();
  // A game in watchesEarlyExit() closed within the early exit window, and nothing its
  // launch started is still running. `game` carries its source, appId and path, and
  // logPath when its output was kept.
  void gameClosedEarly(const QVariantMap& game);

private:
  friend class CoreTests;
  friend class GamingToolsTests;
  struct EmulatorPlan {
    LaunchCommand command;
    QString source, path, core, error, errorCategory;
    bool flatpak = false;
  };
  EmulatorPlan plannedEmulator(const QVariantMap& installation,
                               bool contentAlreadyChecked = false) const;
  bool launchPlannedEmulator(const QVariantMap& installation);
  QString storedSetupKey(const QVariantMap& installation) const;
  [[nodiscard]] GamingTools::Choices toolChoices(const QString& key) const;
  QString m_launchToolsKey;
  bool m_gameModeDefault = false;
  bool m_overlayDefault = false;
  std::function<QString()> m_displayOutput;
  std::function<QByteArray()> m_monitorsReader;
  QString m_rommRoot;
  QSqlDatabase m_setupDatabase;
  QString m_setupConnection;
  QHash<QString,QVariantMap> m_setups;
  bool launchLutris(const QString& id, bool flatpak, bool manageOnly);
  bool launchHeroic(const QString& id, const QString& runner, bool flatpak, bool manageOnly);
  bool launchFaugus(const QString& id, bool flatpak, bool manageOnly);
  bool launchXodus(const QString& id, bool manageOnly);
  bool launchEpic(const QString& appId, bool manageOnly);
  bool launchRetroArch(const QString& contentPath, const QString& corePath, bool flatpak,
                       bool manageOnly, const QString& system = {});
  bool launchPcsx2(const QString& id, bool isElf, bool flatpak, bool manageOnly);
  bool launchRpcs3(const QString& id, const QString& launchTarget, bool flatpak,
                   bool manageOnly);
  bool launchPpsspp(const QString& path, bool flatpak, bool manageOnly);
  bool launchRyujinx(const QString& id, bool flatpak, const QString& flatpakAppId,
                     bool manageOnly);
  bool launchShadps4(const QString& path, bool flatpak, const QString& flatpakAppId,
                     bool manageOnly);
  bool launchCemu(const QString& path, bool flatpak, bool manageOnly);
  bool launchMelonds(const QString& path, bool flatpak, bool manageOnly);
  bool launchXenia(const QString& path, bool manageOnly);
  bool launchLichii(const QString& path, bool manageOnly);
  bool launchDolphin(const QString& path, bool flatpak, bool manageOnly);
  bool launchBattleNet(const QString& id, const QString& prefix, const QString& runner,
                       bool flatpak, bool manageOnly);
  bool launchGog(const QString& id, const QString& installPath, bool manageOnly);
  [[nodiscard]] QString flatpakError(const QString& appId, const QString& launcherName) const;
  void setError(const QString& error);
  bool startCommand(const LaunchCommand& command, bool track, const QString& workingDirectory = {},
                    const QProcessEnvironment& environment = QProcessEnvironment());
  void trackProcess(qint64 pid, bool watchEarlyExit, const QString& logPath);
  bool launchWindowSession(const QString& source, const QString& id, const QString& launchTarget);
  void pollWindowSessions();
  void applyWindowClients(bool ok, const QJsonArray& clients);
  struct WindowTracked {
    QVariantMap installation;
    QString address;
    QString windowClass;
    qint64 startedAt = 0;
    qint64 deadlineMs = 0;
    QString logPath;
    qint64 logOffset = 0;
  };
  QList<WindowTracked> m_windowSessions;
  QTimer m_windowTimer;
  bool m_windowPolling = false;
  int m_windowTimeoutMs = 20000;
  void pollTrackedProcesses();
  struct TrackedProcess {
    qint64 pid = 0;
    qint64 startTime = -1;
    QVariantMap installation;
    qint64 startedAt = 0;
    qint64 startedMs = 0;
    QString logPath;
    bool watchEarlyExit = false;
  };
  SaveBackups* m_saveBackups = nullptr;
  QString m_lastError;
  bool m_preferStandaloneEmulators = false;
  std::function<bool()> m_retroArchHomeOwner;
  // The command, with RetroArch's menu moved off Home when it starts RetroArch itself.
  [[nodiscard]] LaunchCommand withRetroArchHome(LaunchCommand command) const;
  void repairRetroArchHome() const;
  QList<TrackedProcess> m_trackedProcesses;
  QVariantMap m_launchIdentity;
  qint64 m_lastLaunchedPid = 0;
  int m_earlyExitWindowMs = 5000;
  bool m_keepLaunchLogs = true;
  QTimer m_trackTimer;
};
