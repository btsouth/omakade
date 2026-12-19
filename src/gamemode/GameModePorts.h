#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

// The pieces of the desktop Game Mode touches, behind interfaces so the session logic
// can be exercised without a compositor, a sound server, or a shell.

// One compositor output, enabled or not.
struct GameModeOutput {
  int id = -1;
  QString name;        // connector, such as HDMI-A-2
  QString description; // make, model and serial; stable when connectors renumber
  bool enabled = false;
  bool focused = false;
  int width = 0;
  int height = 0;
  // Selector for the workspace the output currently shows. Empty when disabled.
  QString workspace;
  // Width and height are physical pixels; window sizes are these divided by the scale.
  double scale = 1.0;
  // False while the display is enabled but its power is off (DPMS), so it shows nothing.
  bool poweredOn = true;
};

struct GameModeSink {
  QString name;
  QString description;
};

// Omakade's own window as the compositor sees it.
struct GameModeWindow {
  QString address;
  QString workspace;
  QString output;
  bool floating = false;
  // Fullscreen or maximized.
  bool fullscreen = false;
  int fullscreenMode = 0;
  int fullscreenClient = 0;
  [[nodiscard]] bool valid() const { return !address.isEmpty(); }
};

// Identity witnesses come from procfs. A process name never identifies a game; it only marks
// a wrapper such as Gamescope whose children play the game's sound (GameModeGameWindow).
struct GameModeProcess {
  qint64 pid = 0;
  qint64 procStart = -1;
  QString steamAppId;
  // Ambiguity witnesses only: these never authorize muting.
  QString winePrefix;
  QString flatpakAppId;
  [[nodiscard]] bool valid() const { return pid > 0 && procStart >= 0; }
  bool operator==(const GameModeProcess& other) const {
    return pid == other.pid && procStart == other.procStart;
  }
};
struct GameModeGameWindow {
  QString address;
  GameModeProcess process;
  // Hyprland's independent compositor and client modes, captured before parking.
  int fullscreen = 0;
  int fullscreenClient = 0;
  // The window belongs to a wrapper such as Gamescope, so a stream from a process under it is
  // the game's. Any other window's descendants, such as a browser's audio service, are not.
  bool wrapper = false;
};
// A window the launch hold is keeping out of sight.
struct GameModeHeldWindow {
  QString address;
  qint64 pid = 0;
  QString windowClass;
  QString title;
  // The window's own size, when the compositor gives it.
  int width = 0;
  int height = 0;
  // Where the window is, when the compositor gives it.
  QString workspace;
};
// The other windows on the Game Mode workspace, and how many of them could be a game.
// The Steam client's own windows (its library, Big Picture, sign-in and updater) are
// not one, however long Steam stays open.
struct GameModeWorkspaceWindows {
  int windows = 0;
  int possibleGames = 0;
};
struct GameModeDesktopFocus {
  QString output;
  QString workspace;
  QString address;
};
struct GameModeStream {
  quint32 index = 0;
  GameModeProcess process;
  // PipeWire object.serial is unique for the lifetime of a stream. A reusable name,
  // node id or module-stream-restore.id is not a safe token.
  QString token;
  bool muted = false;
  // The owner's parent, its parent and so on, each with its start time, from one process
  // snapshot. A game run inside a wrapper such as Gamescope plays its sound from a child of
  // the process that owns its window. Only a wrapper's window claims such a stream. Not
  // recorded in the recovery journal.
  QVector<GameModeProcess> ancestors;
  [[nodiscard]] bool sameStream(const GameModeStream& other) const {
    return index == other.index && process == other.process && !token.isEmpty() &&
           token == other.token;
  }
};

class GameModeCompositor {
public:
  virtual ~GameModeCompositor() = default;
  // True when outputs, workspaces and windows can be managed. Without it Game Mode
  // stays on the current display and leaves window placement to the compositor.
  [[nodiscard]] virtual bool available() = 0;
  [[nodiscard]] virtual QVector<GameModeOutput> outputs(QString* error = nullptr) = 0;
  virtual bool setOutputEnabled(const QString& name, bool enabled, QString* error = nullptr) = 0;
  [[nodiscard]] virtual GameModeWindow windowForPid(qint64 pid) = 0;
  // How many mapped windows on `workspace` belong to a process other than `pid`. A game
  // or its launcher left there would be stranded on a workspace that is going away.
  [[nodiscard]] virtual int otherWindowsOn(const QString& workspace, qint64 pid) = 0;
  // Addresses of the mapped windows otherWindowsOn counts, so a session can bring them
  // home instead of leaving them on the workspace that is going away.
  [[nodiscard]] virtual QStringList otherWindowAddressesOn(const QString& workspace,
                                                           qint64 pid) = 0;
  // The windows otherWindowsOn counts, with the ones that could be a game counted apart.
  [[nodiscard]] virtual GameModeWorkspaceWindows workspaceWindows(const QString& workspace,
                                                                  qint64 pid) {
    const int windows = otherWindowsOn(workspace, pid);
    return {windows, windows};
  }
  // False means unknown, not an empty workspace. Only mapped game processes,
  // excluding launcher windows, may witness a retained game.
  virtual bool gameWindows(const QString&, qint64, QVector<GameModeGameWindow>*, QString* error) {
    if (error)
      *error = QStringLiteral("Safe game process discovery is unavailable.");
    return false;
  }
  virtual bool processAlive(const GameModeProcess&) { return false; }
  virtual bool desktopFocus(GameModeDesktopFocus*, QString* error) {
    if (error)
      *error = QStringLiteral("Desktop focus discovery is unavailable.");
    return false;
  }
  // Moves the entire existing workspace without following it, then verifies placement.
  virtual bool moveWorkspace(const QString&, const QString&, QString* error) {
    if (error)
      *error = QStringLiteral("Workspace relocation is unavailable.");
    return false;
  }
  // Omakade's placeholder window, which keeps the main window's place in the layout for
  // the session. Invalid until the compositor has mapped it.
  [[nodiscard]] virtual GameModeWindow placeholderForPid(qint64 pid) = 0;
  // Makes the placeholder open out of sight, so mapping it does not disturb the layout.
  virtual bool holdPlaceholder(QString* error = nullptr) = 0;
  // Make the next mapped Game Mode root open directly on `workspace`, fullscreen on
  // `output`, instead of tiling on the current desktop first. An empty workspace
  // withdraws the rule so the root maps as an ordinary window.
  virtual bool prepareOpen(const QString&, const QString&, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Windows cannot open directly in Game Mode.");
    return false;
  }
  // Focuses `output`, moves the window to `workspace` there, and focuses the window. With
  // a `placeholder`, that window first takes the main window's exact place in the layout.
  virtual bool placeWindow(const QString& address, const QString& workspace, const QString& output,
                           const QString& placeholder, QString* error = nullptr) = 0;
  // Moves the window without following it. With a `placeholder`, the window trades places
  // with it instead and so returns to the exact spot it left.
  virtual bool returnWindow(const QString& address, const QString& workspace,
                            const QString& placeholder, QString* error = nullptr) = 0;
  virtual bool focusWindow(const QString& address, QString* error = nullptr) = 0;
  virtual bool setWindowMode(const QString&, int, int, QString* error = nullptr) {
    if (error)
      *error = QStringLiteral("Window presentation cannot be restored.");
    return false;
  }
  // After the library UI settles, restore this game's recorded modes and focus it.
  // Only the owner's root and the verified game window may be changed.
  virtual bool focusGameWindow(const GameModeGameWindow&, qint64, QString* error = nullptr) {
    if (error)
      *error = QStringLiteral("Retained game presentation is unavailable.");
    return false;
  }
  virtual bool focusWorkspace(const QString& workspace, QString* error = nullptr) = 0;
  virtual bool focusOutput(const QString& name, QString* error = nullptr) = 0;

  // While a game starts, windows opening on `workspace`, except Omakade's own, open out of
  // sight and without focus, so a launcher's splash and update windows cannot take focus
  // from the library. An empty workspace withdraws the hold; held windows stay held.
  virtual bool setLaunchHold(const QString&, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Launcher windows cannot be held.");
    return false;
  }
  // Like setLaunchHold, but only for Steam's own windows, while Steam starts in the
  // background. An empty workspace withdraws it.
  virtual bool setSteamHold(const QString&, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Steam's windows cannot be held.");
    return false;
  }
  // False means unknown, not that nothing is held.
  virtual bool heldWindows(QVector<GameModeHeldWindow>*, QString* error) {
    if (error) *error = QStringLiteral("Held windows cannot be listed.");
    return false;
  }
  // Every mapped window, on any workspace. False means unknown.
  virtual bool openWindows(QVector<GameModeHeldWindow>*, QString* error) {
    if (error) *error = QStringLiteral("Windows cannot be listed.");
    return false;
  }
  // Puts a shown window back out of sight with the held ones.
  virtual bool holdWindow(const QString&, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Windows cannot be held.");
    return false;
  }
  // Puts a held window on `workspace` without focusing it.
  virtual bool releaseWindow(const QString&, const QString&, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Held windows cannot be released.");
    return false;
  }
  // Shows a held window floating at `width` by `height` in the middle of `workspace` and
  // focuses it, so a sign-in or prompt can be answered.
  virtual bool presentWindow(const QString&, const QString&, int, int, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Held windows cannot be shown.");
    return false;
  }
  // Whether pointing at the window focuses it. Off while a shown window is answered, so a
  // pointer that wanders off it onto the library does not send it away.
  virtual bool setFollowMouse(const QString&, bool, QString* error = nullptr) {
    if (error) *error = QStringLiteral("Focus cannot follow the pointer here.");
    return false;
  }
};

class GameModeAudio {
public:
  virtual ~GameModeAudio() = default;
  [[nodiscard]] virtual bool available() = 0;
  [[nodiscard]] virtual QVector<GameModeSink> sinks(QString* error = nullptr) = 0;
  [[nodiscard]] virtual QString defaultSink() = 0;
  virtual bool setDefaultSink(const QString& name, QString* error = nullptr) = 0;
  virtual bool streams(QVector<GameModeStream>*, QString* error) {
    if (error)
      *error = QStringLiteral("Safe audio stream discovery is unavailable.");
    return false;
  }
  // Implementations re-read and validate the complete stream identity before writing.
  virtual bool setStreamMuted(const GameModeStream&, bool, QString* error) {
    if (error)
      *error = QStringLiteral("Safe audio stream muting is unavailable.");
    return false;
  }
};

class GameModeNotifications {
public:
  virtual ~GameModeNotifications() = default;
  [[nodiscard]] virtual bool available() = 0;
  // Sets `silenced` and returns true when the current state could be read.
  [[nodiscard]] virtual bool silenced(bool* silenced) = 0;
  virtual bool setSilenced(bool silenced) = 0;
};

// A power-profiles-daemon hold owned by a short-lived helper process (`powerprofilesctl launch`).
// Holding a profile never overwrites Omarchy's remembered AC/battery user preference, drops
// automatically if the user manually selects another profile, and can be released safely across
// crash recovery by verifying `(pid, procStart)`.
struct GameModePowerHold {
  qint64 pid = 0;
  qint64 procStart = -1;
  [[nodiscard]] bool valid() const { return pid > 0 && procStart >= 0; }
};

class GameModePower {
public:
  virtual ~GameModePower() = default;
  [[nodiscard]] virtual bool available() = 0;
  // Sets `onAc` to true when running on mains/AC power or on a desktop with no battery.
  [[nodiscard]] virtual bool onAcPower(bool* onAc, QString* error = nullptr) = 0;
  virtual bool holdPerformance(GameModePowerHold* hold, QString* error = nullptr) = 0;
  // Starts the hold behind a write-before-acquire handshake so the caller can persist
  // `(pid, procStart)` to the recovery journal before the profile hold is acquired.
  virtual bool holdPerformanceWithHandshake(
      GameModePowerHold* hold, const std::function<bool(const GameModePowerHold&)>& beforeAcquire,
      QString* error = nullptr) {
    if (!holdPerformance(hold, error)) return false;
    if (beforeAcquire && !beforeAcquire(*hold)) {
      (void)releaseHold(*hold);
      *hold = {};
      return false;
    }
    return true;
  }
  virtual bool releaseHold(const GameModePowerHold& hold, QString* error = nullptr) = 0;
};

struct GameModeNightLightState {
  bool known = false;
  bool enabled = false;
  int temperature = 0;
};

class GameModeNightLight {
public:
  virtual ~GameModeNightLight() = default;
  [[nodiscard]] virtual bool available() = 0;
  [[nodiscard]] virtual GameModeNightLightState state(QString* error = nullptr) = 0;
  virtual bool disable(QString* error = nullptr) = 0;
  virtual bool restoreTemperature(int temperature, QString* error = nullptr) = 0;
};

class GameModeEffects {
public:
  virtual ~GameModeEffects() = default;
  [[nodiscard]] virtual bool available() = 0;
  [[nodiscard]] virtual bool readOption(const QString& option, int* value,
                                        QString* error = nullptr) = 0;
  virtual bool setOption(const QString& option, int value, QString* error = nullptr) = 0;
};
