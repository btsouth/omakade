#pragma once

#include <QString>
#include <QObject>
#include <functional>
#include <memory>
#include <QProcessEnvironment>

// The in-game guide is an Omarchy shell plugin shipped inside the package. Omakade links it
// into the user's plugin folder and enables it the first time it runs, so installing or
// upgrading the package is all a user does.
namespace GuidePlugin {

inline constexpr auto kId = "omakade.guide";

struct Paths {
  QString pluginsDir;                              // ~/.config/omarchy/plugins
  QString shellConfig;                             // ~/.config/omarchy/shell.json
  QString bundledDir;                              // <prefix>/share/omakade/omarchy-plugin
  QString markerPath;                              // set once the plugin has been enabled
  QString shellProgram = QStringLiteral("omarchy-shell");
  // Reloading plugins keeps their compiled QML, so a changed guide needs a shell restart.
  QString restartProgram = QStringLiteral("omarchy-restart-shell");
};

Paths defaultPaths(const QString& configRoot, const QString& stateRoot, const QString& applicationDir);

// The plugin can be summoned: its manifest resolves and the shell has it enabled.
bool usable(const Paths& paths);
// Marker and manifest exist and shell.json parses cleanly without omakade.guide (user disabled it).
bool explicitlyDisabled(const Paths& paths);

// Opt-in Omarchy bar status widget (`bar.layout` entry in ~/.config/omarchy/shell.json).
bool barWidgetAvailable(const Paths& paths);
bool barWidgetEnabled(const Paths& paths);
bool setBarWidgetEnabled(const Paths& paths, bool enabled);

// Links the packaged plugin when nothing occupies its folder (a user's own copy or link is
// never replaced) and enables it once. Without Omarchy's shell running it enables nothing
// and tries again on the next launch. May wait for a shell restart when plugin files changed;
// call ensureAsync() from UI or resident threads. Returns true once enabled and reloaded.
struct RetryState {
  bool rescanned = false;
  bool pendingBarStrip = false;
  bool lastLocked = false;
  int attempts = 0;
  int barStripAttempts = 0;
  int reloadAttempts = 0;
  int configErrors = 0;
};
bool ensure(const Paths& paths, const std::shared_ptr<RetryState>& retry = {},
            const QProcessEnvironment& environment = QProcessEnvironment::systemEnvironment(),
            const std::function<bool()>& calm = {});
// Only called during a calm startup, never by toggle. Work stays off the owner thread.
void ensureAsync(const Paths& paths, QObject* owner, std::function<void(bool)> done = {},
                 const std::shared_ptr<RetryState>& retry = {},
                 const QProcessEnvironment& environment = QProcessEnvironment::systemEnvironment(),
                 const std::function<bool()>& calm = {});

}  // namespace GuidePlugin
