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
  [[nodiscard]] bool isDefault() const {
    return gamemode.isEmpty() && mangohud.isEmpty() && gamescope.isEmpty();
  }
};
[[nodiscard]] bool validChoice(const QString& value);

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

// The line for Steam's launch options with the installed tools, or empty when neither
// GameMode nor MangoHud is installed.
[[nodiscard]] QString steamLaunchOptions(const Installed& tools);

// Where Gamescope writes the frame rate the guide reads, one file per launch.
[[nodiscard]] QString statsDirectory();
// Removes stats files no running Gamescope still names. Returns how many it removed.
int sweepStaleStats();

} // namespace GamingTools
