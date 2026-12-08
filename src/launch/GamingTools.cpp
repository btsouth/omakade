#include "launch/GamingTools.h"

#include "launch/GameLauncher.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStandardPaths>
#include <cmath>

namespace GamingTools {

Scope scope(const QString& source) {
  if (GameLauncher::isWindowSessionSource(source)) return Scope::None;
  if (source == QLatin1String("Steam")) return Scope::Steam;
  if (GameLauncher::isDirectSourceName(source) || GameLauncher::isEmulatorSourceName(source) ||
      source == QLatin1String("Xenia") || source == QLatin1String("Lichii") ||
      source == QLatin1String("GOG") || source == QLatin1String("Battle.net"))
    return Scope::Omakade;
  return Scope::Launcher;
}

bool validChoice(const QString& value) {
  return value.isEmpty() || value == QLatin1String("on") || value == QLatin1String("off");
}

Installed installed() {
  return {!QStandardPaths::findExecutable(QStringLiteral("gamemoderun")).isEmpty(),
          !QStandardPaths::findExecutable(QStringLiteral("mangohud")).isEmpty(),
          !QStandardPaths::findExecutable(QStringLiteral("gamescope")).isEmpty()};
}

Plan resolve(const Choices& game, bool gamemodeDefault, bool overlayDefault,
             const Installed& tools) {
  const auto pick = [](const QString& choice, bool fallback) {
    return choice == QLatin1String("on") ? true : choice == QLatin1String("off") ? false : fallback;
  };
  return {tools.gamemode && pick(game.gamemode, gamemodeDefault),
          tools.mangohud && pick(game.mangohud, overlayDefault),
          tools.gamescope && game.gamescope == QLatin1String("on")};
}

Display display(const QByteArray& monitorsJson, const QString& output) {
  const auto monitors = QJsonDocument::fromJson(monitorsJson).array();
  for (const auto& value : monitors) {
    const auto monitor = value.toObject();
    if (output.isEmpty() ? !monitor.value(QStringLiteral("focused")).toBool()
                         : monitor.value(QStringLiteral("name")).toString() != output)
      continue;
    Display result{monitor.value(QStringLiteral("width")).toInt(),
                   monitor.value(QStringLiteral("height")).toInt(),
                   static_cast<int>(std::lround(monitor.value(QStringLiteral("refreshRate")).toDouble()))};
    // Hyprland reports the mode; a display turned a quarter turn shows it the other way up.
    if (monitor.value(QStringLiteral("transform")).toInt() % 2 == 1)
      std::swap(result.width, result.height);
    if (!result.valid()) return {};
    return result;
  }
  return {};
}

Wrapped wrap(const LaunchCommand& game, const QProcessEnvironment& environment, const Plan& plan,
             const QList<QPair<QString, QString>>& mango, const Display& display,
             const QString& statsPath) {
  Wrapped result{game, environment};
  if (!mango.isEmpty()) result.environment.remove(QStringLiteral("MANGOHUD_FPS_LIMIT"));
  // MangoHud's variable alone reaches only Vulkan games; its launcher also loads the overlay
  // into OpenGL ones, as RetroArch and many emulators draw.
  QStringList inner;
  if (plan.gamemode) inner << QStringLiteral("gamemoderun");
  if (plan.overlay) inner << QStringLiteral("mangohud");
  inner << game.program << game.arguments;
  if (!plan.gamescope) {
    for (const auto& [name, value] : mango) result.environment.insert(name, value);
    if (inner.size() > game.arguments.size() + 1) result.command = {inner.first(), inner.mid(1)};
    return result;
  }
  // MangoHud's layer would otherwise load into Gamescope itself.
  for (const auto& entry : mango) result.environment.remove(entry.first);
  QStringList arguments{QStringLiteral("-f")};
  if (display.valid()) {
    // The game draws at the display's size too, not Gamescope's default of 1280x720.
    const QString width = QString::number(display.width), height = QString::number(display.height);
    arguments << QStringLiteral("-W") << width << QStringLiteral("-H") << height
              << QStringLiteral("-w") << width << QStringLiteral("-h") << height;
    if (display.refresh > 0) arguments << QStringLiteral("-r") << QString::number(display.refresh);
  }
  if (!statsPath.isEmpty()) arguments << QStringLiteral("--stats-path") << statsPath;
  arguments << QStringLiteral("--");
  if (!mango.isEmpty()) {
    arguments << QStringLiteral("env");
    for (const auto& [name, value] : mango) arguments << name + QLatin1Char('=') + value;
  }
  arguments << inner;
  result.command = {QStringLiteral("gamescope"), arguments};
  return result;
}

QString steamLaunchOptions(const Installed& tools) {
  QStringList words;
  if (tools.gamemode) words << QStringLiteral("gamemoderun");
  if (tools.mangohud) words << QStringLiteral("mangohud");
  if (words.isEmpty()) return {};
  return (words << QStringLiteral("%command%")).join(QLatin1Char(' '));
}

QString statsDirectory() {
  return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
         QStringLiteral("/guide-gamescope");
}

int sweepStaleStats() {
  const QFileInfoList files =
      QDir(statsDirectory()).entryInfoList({QStringLiteral("omakade-*.stats")}, QDir::Files);
  if (files.isEmpty()) return 0;
  // A running Gamescope names its stats file on its command line.
  QSet<QString> inUse;
  const QStringList processes =
      QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString& pid : processes) {
    if (pid.isEmpty() || !pid.front().isDigit()) continue;
    QFile command(QStringLiteral("/proc/") + pid + QStringLiteral("/cmdline"));
    if (!command.open(QIODevice::ReadOnly)) continue;
    for (const QByteArray& argument : command.read(256 * 1024).split('\0'))
      if (argument.endsWith(".stats"))
        inUse.insert(QDir::cleanPath(QString::fromLocal8Bit(argument)));
  }
  const QDateTime settled = QDateTime::currentDateTime().addSecs(-60);
  int removed = 0;
  for (const QFileInfo& file : files) {
    if (inUse.contains(QDir::cleanPath(file.absoluteFilePath())) || file.lastModified() > settled)
      continue;
    if (QFile::remove(file.absoluteFilePath())) ++removed;
  }
  return removed;
}

} // namespace GamingTools
