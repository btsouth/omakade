#pragma once

#include "gamemode/GameModePorts.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <functional>

struct GameModeSettings {
  // Empty name and description mean the display Omakade is already on.
  QString outputName;
  QString outputDescription;
  // Empty keeps the current sound output.
  QString sinkName;
  bool silenceNotifications = true;
  // Start the Steam client minimized when a session starts, so Steam games open sooner.
  bool warmSteam = false;
  // Keep a launcher's windows out of sight while a game starts. See LaunchHold.
  bool holdLaunchers = false;
  // Hold the Performance power profile on AC power (never overwrites user preference).
  bool performanceProfile = true;
  // Also hold Performance when running on battery.
  bool performanceProfileOnBattery = false;
  // Temporarily pause Omarchy night light (hyprsunset) during Game Mode.
  bool pauseNightLight = true;
  // Enable fullscreen-only VRR (misc:vrr 2) during Game Mode if currently off.
  bool enableVrr = false;
  // Disable compositor blur and animations during Game Mode.
  bool disableEffects = false;
};

// Everything a session changed, written to disk before each change so an interrupted
// session can still be undone by the next start or by `omakade --game-mode-exit`.
enum class GameModePhase { Ended, Active, DesktopRetained };

struct GameModeState {
  GameModePhase phase = GameModePhase::Active;
  qint64 ownerStart = -1;
  bool temporaryWindow = false;
  bool desktopPending = false;
  // Fatal retention failures must finish cleanup before another resume can start.
  bool retentionEnding = false;
  QString focusedWorkspace;
  QString focusedWindow;
  QString lastGameWindow;
  QVector<GameModeGameWindow> games;
  QVector<GameModeStream> mutedStreams;
  qint64 ownerPid = 0;
  QString output; // display the session is on; empty when unmanaged
  bool enabledOutput = false;
  QString outputWorkspace;   // what that display showed before
  QString focusedOutput;     // display that had focus before
  QString windowWorkspace;   // where Omakade's window was
  int windowFullscreen = -1; // -1 for an older journal without window modes
  int windowFullscreenClient = -1;
  // Set before the window is moved, so a move that fails halfway still gets focus put back.
  bool windowPlaced = false;
  // A placeholder window holds the main window's place in the layout.
  bool placeholder = false;
  QString previousSink;
  QString sessionSink;
  bool silencedNotifications = false;
  // Journal v3: system-level effects with write-before-change and unchanged-only restore.
  GameModePowerHold powerHold;
  bool nightLightPaused = false;
  int nightLightPreviousTemp = 0;
  bool vrrChanged = false;
  int vrrPrevious = -1;
  int vrrApplied = -1;
  bool blurChanged = false;
  int blurPrevious = -1;
  bool animationsChanged = false;
  int animationsPrevious = -1;

  [[nodiscard]] QJsonObject toJson() const;
  [[nodiscard]] static bool fromJson(const QJsonObject& object, GameModeState* state);
};

// Enters and leaves Game Mode. Every call is synchronous and bounded, so the
// application runs it off the GUI thread.
//
// The promise is narrow on purpose: entering either completes or undoes itself, and
// leaving puts back exactly what entering changed. A display that was already on stays
// on, a sound output the user switched during the session is left alone, and nothing
// outside the session's own display, window and workspace is touched.
class GameModeController {
public:
  struct Result {
    bool ok = false;
    bool resumedGame = false;
    QString error;
    // Things that could not be put back or were skipped, for the status line and the log.
    QStringList notes;
    QString output;
    // Recovery could not read its record and set it aside instead of undoing a session.
    bool setAside = false;
  };
  struct Timings {
    int pollStepMs = 250;
    // Omakade's placeholder maps within a frame or two.
    int placeholderWaitMs = 1500;
    int placeholderStepMs = 40;
    // Cold starts can request Game Mode before the compositor has mapped the window.
    int windowWaitMs = 3000;
    // Televisions can take several seconds to accept a mode once enabled.
    int outputWaitMs = 10000;
    // An HDMI sink only appears once its display is live.
    int sinkWaitMs = 8000;
  };

  using Sleep = std::function<void(int milliseconds)>;
  using OwnerAlive = std::function<bool(qint64 pid)>;
  // Shows or hides the placeholder window. Called from the worker thread, so it must not
  // wait on the GUI thread.
  using Placeholder = std::function<void(bool visible)>;

  // The workspace Game Mode owns. It exists only while a session is on it.
  [[nodiscard]] static QString workspace();

  GameModeController(GameModeCompositor* compositor, GameModeAudio* audio,
                     GameModeNotifications* notifications, const QString& statePath,
                     Sleep sleep = {}, OwnerAlive ownerAlive = {});

  void setTimings(Timings timings) {
    if (timings.pollStepMs < 1) timings.pollStepMs = 1;
    if (timings.placeholderStepMs < 1) timings.placeholderStepMs = 1;
    m_timings = timings;
  }

  // Without one, the window is moved to Game Mode and back and the compositor decides
  // where it lands on return.
  void setPlaceholder(Placeholder placeholder) { m_placeholder = std::move(placeholder); }
  void setPower(GameModePower* power) { m_power = power; }
  void setNightLight(GameModeNightLight* nightLight) { m_nightLight = nightLight; }
  void setEffects(GameModeEffects* effects) { m_effects = effects; }

  [[nodiscard]] Result enter(const GameModeSettings& settings, qint64 windowPid);
  [[nodiscard]] Result exit(qint64 windowPid);
  [[nodiscard]] Result park(qint64 windowPid);
  [[nodiscard]] Result resume(const GameModeSettings& settings, qint64 windowPid);
  [[nodiscard]] Result refreshParked();
  [[nodiscard]] bool temporaryWindow() const { return m_temporaryWindow; }
  [[nodiscard]] bool focusRetainedGame();
  void setTemporaryWindow(bool temporary) { m_temporaryWindow = temporary; }
  // Told the display a hidden root is about to open on, just before it is shown.
  void setOpenOutput(std::function<void(const QString&)> callback) { m_openOutput = std::move(callback); }
  void setWindowVisibility(std::function<void(bool)> callback) {
    m_windowVisibility = std::move(callback);
  }

  // Runs after recording game presentation, before returning the desktop. Nonblocking.
  void setBeforeParkRestore(std::function<void()> callback) {
    m_beforeParkRestore = std::move(callback);
  }

  // Undoes a session left behind by a process that is gone. A no-op without one.
  [[nodiscard]] Result recover();

  // Synchronizes the active performance power hold with current AC/battery power state
  // (releases the hold if unplugged while performanceProfileOnBattery is false, and
  // re-acquires it when plugged back in).
  void syncPowerHold(const GameModeSettings& settings);

  [[nodiscard]] bool active() const { return m_active; }
  [[nodiscard]] bool parked() const { return m_parked; }
  [[nodiscard]] GameModePhase phase() const {
    return m_active   ? GameModePhase::Active
           : m_parked ? GameModePhase::DesktopRetained
                      : GameModePhase::Ended;
  }
  [[nodiscard]] const GameModeState& state() const { return m_state; }

  // Picks the configured display: by description first, since connector names move
  // between ports and reboots, then by connector. Returns -1 when it is not connected.
  [[nodiscard]] static int findOutput(const QVector<GameModeOutput>& outputs, const QString& name,
                                      const QString& description);

private:
  [[nodiscard]] bool managed() const;
  // Withdraws a launch hold a session left behind and returns what it held to the
  // session workspace, where restoring the desktop finds it like any other window.
  void endLaunchHold();
  [[nodiscard]] bool save(const GameModeState& state) const;
  // Why a record could not be loaded. Only a damaged one is safe to set aside.
  enum class LoadFailure { None, Missing, Unopened, Newer, Damaged };
  [[nodiscard]] bool load(GameModeState* state, LoadFailure* failure) const;
  [[nodiscard]] Result setAsideUnreadable();
  void forget() const;
  // Shared by leaving, by a failed entry, and by recovery. Returns false when something
  // that needed undoing could not be undone.
  bool focusDesktop(const GameModeState& state, QStringList* notes);
  void applySystemEffects(const GameModeSettings& settings, GameModeState& state,
                          QStringList* notes);
  void restoreSystemEffects(GameModeState& state, QStringList* notes, bool* complete);
  bool restore(GameModeState& state, qint64 windowPid, bool ownerGone, QStringList* notes,
               bool retained = false);
  bool muteGames(QString* error);
  bool unmuteGames(QStringList* notes);
  bool captureDesktop(GameModeState* state, QString* error,
                      const QVector<GameModeOutput>* outputs = nullptr);
  bool exposeGames(QStringList* notes, bool focus);
  bool finishRetention(qint64 windowPid, QStringList* notes);
  void visibility(bool visible) const;

  [[nodiscard]] bool waitFor(const std::function<bool()>& ready, int timeoutMs,
                             int stepMs, bool windowEvents = false) const;
  void showPlaceholder(bool visible) const;

  GameModeCompositor* m_compositor = nullptr;
  GameModeAudio* m_audio = nullptr;
  GameModeNotifications* m_notifications = nullptr;
  GameModePower* m_power = nullptr;
  GameModeNightLight* m_nightLight = nullptr;
  GameModeEffects* m_effects = nullptr;
  QString m_statePath;
  Sleep m_sleep;
  OwnerAlive m_ownerAlive;
  Timings m_timings;
  Placeholder m_placeholder;
  GameModeState m_state;
  GameModeSettings m_sessionSettings;
  bool m_active = false;
  bool m_parked = false;
  bool m_temporaryWindow = false;
  std::function<void(bool)> m_windowVisibility;
  std::function<void(const QString&)> m_openOutput;
  std::function<void()> m_beforeParkRestore;
};
