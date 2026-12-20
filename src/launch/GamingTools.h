#pragma once

#include "launch/LaunchCommand.h"

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QProcessEnvironment>
#include <QString>

// GameMode, the MangoHud overlay and Gamescope, the gaming tools Omarchy installs from
// Install > Gaming > Gaming Tools. Omakade adds them only to games it starts itself; a
// launcher such as Steam or Heroic starts its own games and has its own settings for them.
namespace GamingTools {

// Who can add the tools to a source's games.
enum class Scope {
  Omakade,  // Omakade starts the game: emulators, manual games, Kyty, ports, GOG, Xenia...
  Steam,    // Steam starts it; its launch options take a line the user can copy.
  Launcher, // Heroic, Lutris, Faugus, Xodus and other launchers start it.
  None,     // Game Vibes and other window sessions: a browser, nothing to add.
};
[[nodiscard]] Scope scope(const QString& source);

// A per-game choice: empty follows the default, otherwise "on" or "off".
struct Choices {
  QString gamemode;
  QString mangohud;
  QString gamescope;
  int gamescopeWidth = 0;
  int gamescopeHeight = 0;
  QString gamescopeScaler;
  QString gamescopeFilter;
  int gamescopeSharpness = -1;
  int gamescopeFpsLimit = 0;
  bool gamescopeVrr = false;
  bool gamescopeHdr = false;
  QStringList customArgs;
  QList<QPair<QString, QString>> customEnv;
  QString protonRunner;

  [[nodiscard]] bool hasAdvancedGamescope() const {
    return gamescopeWidth > 0 || gamescopeHeight > 0 || !gamescopeScaler.isEmpty() ||
           !gamescopeFilter.isEmpty() || gamescopeSharpness >= 0 || gamescopeFpsLimit > 0 ||
           gamescopeVrr || gamescopeHdr;
  }
  [[nodiscard]] bool hasLaunchOverrides() const {
    return !customArgs.isEmpty() || !customEnv.isEmpty() || !protonRunner.isEmpty();
  }
  [[nodiscard]] bool isDefault() const {
    return gamemode.isEmpty() && mangohud.isEmpty() && gamescope.isEmpty() &&
           !hasAdvancedGamescope() && !hasLaunchOverrides();
  }
};
[[nodiscard]] bool validChoice(const QString& value);
[[nodiscard]] bool validScaler(const QString& value);
[[nodiscard]] bool validFilter(const QString& value);
[[nodiscard]] bool validEnvKey(const QString& key);
[[nodiscard]] bool validProtonRunnerName(const QString& name);
[[nodiscard]] bool isDangerousEnvKey(const QString& key);
[[nodiscard]] bool isSensitiveEnvKey(const QString& key);

[[nodiscard]] QStringList parseCustomArgsJson(const QString& json, bool* ok = nullptr);
[[nodiscard]] QString serializeCustomArgsJson(const QStringList& args);
[[nodiscard]] QList<QPair<QString, QString>> parseCustomEnvJson(const QString& json,
                                                                bool* ok = nullptr);
[[nodiscard]] QString serializeCustomEnvJson(const QList<QPair<QString, QString>>& env,
                                             bool redactSensitive = false,
                                             int* redactedCount = nullptr);

struct ProtonRunner {
  QString name;
  QString path;
};
[[nodiscard]] QVector<ProtonRunner> discoveredProtonRunners(const QStringList& searchRoots = {});
[[nodiscard]] QString resolveProtonRunner(const QString& name,
                                          const QStringList& searchRoots = {});

struct Installed {
  bool gamemode = false;
  bool mangohud = false;
  bool gamescope = false;
};
// Looks the tools up on PATH.
[[nodiscard]] Installed installed();

// What one launch runs with.
struct Plan {
  bool gamemode = false;
  bool overlay = false;
  bool gamescope = false;
  int gamescopeWidth = 0;
  int gamescopeHeight = 0;
  QString gamescopeScaler;
  QString gamescopeFilter;
  int gamescopeSharpness = -1;
  int gamescopeFpsLimit = 0;
  bool gamescopeVrr = false;
  bool gamescopeHdr = false;
  QStringList customArgs;
  QList<QPair<QString, QString>> customEnv;
  QString protonRunner;
};
// A game's own choice wins over the default. Gamescope has no default: it is only used for
// a game set to use it. A tool that is not installed is never used.
[[nodiscard]] Plan resolve(const Choices& game, bool gamemodeDefault, bool overlayDefault,
                           const Installed& tools);

// The size and refresh rate Gamescope opens at: the display's mode in physical pixels.
struct Display {
  int width = 0;
  int height = 0;
  int refresh = 0;
  bool hdrCapable = false;
  [[nodiscard]] bool valid() const { return width > 0 && height > 0; }
};
// From `hyprctl -j monitors`: the named output, or the focused one when no name is given.
// Width and height swap for a display turned on its side, and the refresh rate is rounded.
[[nodiscard]] Display display(const QByteArray& monitorsJson, const QString& output = {});

// The command and environment a launch runs: [gamescope … --] [env MANGOHUD…] [gamemoderun]
// [mangohud] game. `mango` holds the MangoHud variables the guide's stats need, empty when
// MangoHud is not used; the overlay adds MangoHud's launcher so OpenGL games show it too.
// Under Gamescope the variables, GameMode and MangoHud go to the game inside it only.
struct Wrapped {
  LaunchCommand command;
  QProcessEnvironment environment;
};
[[nodiscard]] Wrapped wrap(const LaunchCommand& game, const QProcessEnvironment& environment,
                           const Plan& plan, const QList<QPair<QString, QString>>& mango,
                           const Display& display = {}, const QString& statsPath = {});

// The line for Steam's launch options. When choices are default, emits installed tools
// (`gamemoderun mangohud %command%`); otherwise reflects the game's custom tools, Gamescope
// flags, environment variables, and extra arguments.
[[nodiscard]] QString steamLaunchOptions(const Installed& tools, const Choices& choices = {},
                                         const Display& display = {});

// Where Gamescope writes the frame rate the guide reads, one file per launch.
[[nodiscard]] QString statsDirectory();
// Removes stats files no running Gamescope still names. Returns how many it removed.
int sweepStaleStats();

} // namespace GamingTools
