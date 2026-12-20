#include "launch/GamingTools.h"

#include "launch/GameLauncher.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace GamingTools {
namespace {
constexpr int kMaxCustomEntries = 64;
constexpr int kMaxArgOrValueLength = 4096;

QString shellQuote(const QString& value) {
  static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_./:@%+=-]+$"));
  if (!value.isEmpty() && safe.match(value).hasMatch()) return value;
  QString quoted = value;
  quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
  return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}

QStringList buildGamescopeArgs(const Plan& plan, const Display& display,
                               const QString& statsPath) {
  QStringList arguments{QStringLiteral("-f")};
  if (display.valid()) {
    const QString outW = QString::number(display.width);
    const QString outH = QString::number(display.height);
    const int renderW = (plan.gamescopeWidth >= 320 && plan.gamescopeWidth <= 7680 &&
                         plan.gamescopeHeight >= 200 && plan.gamescopeHeight <= 4320)
                            ? plan.gamescopeWidth
                            : display.width;
    const int renderH = (plan.gamescopeWidth >= 320 && plan.gamescopeWidth <= 7680 &&
                         plan.gamescopeHeight >= 200 && plan.gamescopeHeight <= 4320)
                            ? plan.gamescopeHeight
                            : display.height;
    arguments << QStringLiteral("-W") << outW << QStringLiteral("-H") << outH
              << QStringLiteral("-w") << QString::number(renderW)
              << QStringLiteral("-h") << QString::number(renderH);
    if (display.refresh > 0) arguments << QStringLiteral("-r") << QString::number(display.refresh);
  } else if (plan.gamescopeWidth >= 320 && plan.gamescopeWidth <= 7680 &&
             plan.gamescopeHeight >= 200 && plan.gamescopeHeight <= 4320) {
    arguments << QStringLiteral("-w") << QString::number(plan.gamescopeWidth)
              << QStringLiteral("-h") << QString::number(plan.gamescopeHeight);
  }
  if (plan.gamescopeFpsLimit > 0 && plan.gamescopeFpsLimit <= 1000) {
    arguments << QStringLiteral("--framerate-limit") << QString::number(plan.gamescopeFpsLimit);
  }
  if (!plan.gamescopeScaler.isEmpty() && validScaler(plan.gamescopeScaler)) {
    arguments << QStringLiteral("-S") << plan.gamescopeScaler;
  }
  if (!plan.gamescopeFilter.isEmpty() && validFilter(plan.gamescopeFilter)) {
    arguments << QStringLiteral("-F") << plan.gamescopeFilter;
    if ((plan.gamescopeFilter == QLatin1String("fsr") ||
         plan.gamescopeFilter == QLatin1String("nis")) &&
        plan.gamescopeSharpness >= 0 && plan.gamescopeSharpness <= 20) {
      arguments << QStringLiteral("--fsr-sharpness") << QString::number(plan.gamescopeSharpness);
    }
  }
  if (plan.gamescopeVrr) arguments << QStringLiteral("--adaptive-sync");
  if (plan.gamescopeHdr && display.hdrCapable) arguments << QStringLiteral("--hdr-enabled");
  if (!statsPath.isEmpty()) arguments << QStringLiteral("--stats-path") << statsPath;
  return arguments;
}

QStringList defaultProtonSearchRoots() {
  const QString home = QDir::homePath();
  return {
      home + QStringLiteral("/.local/share/Steam/compatibilitytools.d"),
      home + QStringLiteral("/.steam/root/compatibilitytools.d"),
      home + QStringLiteral("/.local/share/Steam/steamapps/common"),
      home + QStringLiteral("/.steam/root/steamapps/common"),
      QStringLiteral("/usr/share/steam/compatibilitytools.d"),
  };
}
} // namespace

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

bool validScaler(const QString& value) {
  return value.isEmpty() || value == QLatin1String("auto") || value == QLatin1String("integer") ||
         value == QLatin1String("fit") || value == QLatin1String("fill") ||
         value == QLatin1String("stretch");
}

bool validFilter(const QString& value) {
  return value.isEmpty() || value == QLatin1String("linear") ||
         value == QLatin1String("nearest") || value == QLatin1String("fsr") ||
         value == QLatin1String("nis") || value == QLatin1String("pixel") ||
         value == QLatin1String("sgsr");
}

bool validEnvKey(const QString& key) {
  static const QRegularExpression pattern(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]{0,127}$"));
  return pattern.match(key).hasMatch();
}

bool validProtonRunnerName(const QString& name) {
  if (name.isEmpty()) return true;
  if (name.size() > 128 || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
      name.contains(QChar::Null) || name == QLatin1String(".") || name == QLatin1String("..") ||
      name.contains(QStringLiteral(".."))) {
    return false;
  }
  return true;
}

bool isDangerousEnvKey(const QString& key) {
  const QString upper = key.toUpper();
  static const QSet<QString> exact{
      QStringLiteral("PATH"),             QStringLiteral("WINEDLLOVERRIDES"),
      QStringLiteral("WINEDLLPATH"),      QStringLiteral("PROTONPATH"),
      QStringLiteral("VK_ADD_LAYER_PATH"), QStringLiteral("VK_ICD_FILENAMES"),
      QStringLiteral("VK_DRIVER_FILES"),  QStringLiteral("QT_PLUGIN_PATH"),
      QStringLiteral("GST_PLUGIN_PATH"),  QStringLiteral("PYTHONPATH"),
      QStringLiteral("PYTHONSTARTUP"),    QStringLiteral("PERL5OPT"),
      QStringLiteral("RUBYOPT"),          QStringLiteral("NODE_OPTIONS"),
      QStringLiteral("BASH_ENV"),         QStringLiteral("ENV"),
      QStringLiteral("ZDOTDIR"),          QStringLiteral("GCONV_PATH"),
      QStringLiteral("IFS"),
  };
  return exact.contains(upper) || upper.startsWith(QStringLiteral("LD_")) ||
         upper.startsWith(QStringLiteral("DYLD_"));
}

bool isSensitiveEnvKey(const QString& key) {
  const QString upper = key.toUpper();
  static const QStringList markers{
      QStringLiteral("TOKEN"),    QStringLiteral("SECRET"),     QStringLiteral("PASSWORD"),
      QStringLiteral("PASSWD"),   QStringLiteral("API_KEY"),    QStringLiteral("APIKEY"),
      QStringLiteral("ACCESS_KEY"), QStringLiteral("PRIVATE_KEY"), QStringLiteral("COOKIE"),
      QStringLiteral("AUTH"),     QStringLiteral("CREDENTIAL"),
  };
  for (const QString& marker : markers) {
    if (upper.contains(marker)) return true;
  }
  return false;
}

QStringList parseCustomArgsJson(const QString& json, bool* ok) {
  if (ok) *ok = true;
  if (json.trimmed().isEmpty()) return {};
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
  if (err.error != QJsonParseError::NoError || !doc.isArray()) {
    if (ok) *ok = false;
    return {};
  }
  const QJsonArray arr = doc.array();
  if (arr.size() > kMaxCustomEntries) {
    if (ok) *ok = false;
    return {};
  }
  QStringList args;
  args.reserve(arr.size());
  for (const QJsonValue& val : arr) {
    if (!val.isString()) {
      if (ok) *ok = false;
      return {};
    }
    const QString s = val.toString();
    if (s.size() > kMaxArgOrValueLength || s.contains(QChar::Null)) {
      if (ok) *ok = false;
      return {};
    }
    args.append(s);
  }
  return args;
}

QString serializeCustomArgsJson(const QStringList& args) {
  if (args.isEmpty()) return {};
  QJsonArray arr;
  for (const QString& arg : args) {
    if (arr.size() >= kMaxCustomEntries) break;
    if (arg.size() > kMaxArgOrValueLength || arg.contains(QChar::Null)) continue;
    arr.append(arg);
  }
  if (arr.isEmpty()) return {};
  return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QList<QPair<QString, QString>> parseCustomEnvJson(const QString& json, bool* ok) {
  if (ok) *ok = true;
  if (json.trimmed().isEmpty()) return {};
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) {
    if (ok) *ok = false;
    return {};
  }
  const QJsonObject obj = doc.object();
  if (obj.size() > kMaxCustomEntries) {
    if (ok) *ok = false;
    return {};
  }
  QList<QPair<QString, QString>> env;
  env.reserve(obj.size());
  QStringList keys = obj.keys();
  keys.sort();
  for (const QString& key : keys) {
    if (!validEnvKey(key)) {
      if (ok) *ok = false;
      return {};
    }
    const QJsonValue val = obj.value(key);
    if (!val.isString()) {
      if (ok) *ok = false;
      return {};
    }
    const QString s = val.toString();
    if (s.size() > kMaxArgOrValueLength || s.contains(QChar::Null)) {
      if (ok) *ok = false;
      return {};
    }
    env.append({key, s});
  }
  return env;
}

QString serializeCustomEnvJson(const QList<QPair<QString, QString>>& env, bool redactSensitive,
                               int* redactedCount) {
  if (redactedCount) *redactedCount = 0;
  if (env.isEmpty()) return {};
  QJsonObject obj;
  for (const auto& [key, value] : env) {
    if (obj.size() >= kMaxCustomEntries) break;
    if (!validEnvKey(key) || value.size() > kMaxArgOrValueLength || value.contains(QChar::Null)) {
      continue;
    }
    if (redactSensitive && isSensitiveEnvKey(key)) {
      if (redactedCount) ++(*redactedCount);
      continue;
    }
    obj.insert(key, value);
  }
  if (obj.isEmpty()) return {};
  return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

QVector<ProtonRunner> discoveredProtonRunners(const QStringList& searchRoots) {
  const QStringList roots = searchRoots.isEmpty() ? defaultProtonSearchRoots() : searchRoots;
  QVector<ProtonRunner> runners;
  QSet<QString> seenPaths;
  QSet<QString> seenNames;
  for (const QString& root : roots) {
    QDir dir(root);
    if (!dir.exists()) continue;
    const QFileInfoList entries = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo& entry : entries) {
      const QString name = entry.fileName();
      if (!validProtonRunnerName(name)) continue;
      const QString canonical = entry.canonicalFilePath();
      if (canonical.isEmpty() || seenPaths.contains(canonical)) continue;
      // Compatibility tools and Steam Proton directories contain an executable `proton` script.
      const QFileInfo protonFile(canonical + QStringLiteral("/proton"));
      if (!protonFile.isFile() || !protonFile.isExecutable()) continue;
      if (seenNames.contains(name)) continue;
      seenPaths.insert(canonical);
      seenNames.insert(name);
      runners.append({name, canonical});
    }
  }
  // Locale-independent natural version comparison (so GE-Proton10-1 > GE-Proton9-25 > GE-Proton9-9
  // even under LC_ALL=C where QCollator ignores numeric mode).
  const auto compareNatural = [](const QString& a, const QString& b) -> int {
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < a.size() && j < b.size()) {
      if (a.at(i).isDigit() && b.at(j).isDigit()) {
        const qsizetype i0 = i;
        const qsizetype j0 = j;
        while (i < a.size() && a.at(i).isDigit()) ++i;
        while (j < b.size() && b.at(j).isDigit()) ++j;
        const quint64 va = a.mid(i0, i - i0).toULongLong();
        const quint64 vb = b.mid(j0, j - j0).toULongLong();
        if (va != vb) return va < vb ? -1 : 1;
        if ((i - i0) != (j - j0)) return (i - i0) < (j - j0) ? -1 : 1;
      } else {
        const QChar ca = a.at(i).toLower();
        const QChar cb = b.at(j).toLower();
        if (ca != cb) return ca < cb ? -1 : 1;
        ++i;
        ++j;
      }
    }
    if (i != a.size() || j != b.size()) return i < a.size() ? 1 : -1;
    return QString::compare(a, b, Qt::CaseSensitive);
  };
  std::sort(runners.begin(), runners.end(), [&](const ProtonRunner& a, const ProtonRunner& b) {
    // Prefer GE-Proton builds first, then newest numeric version descending (e.g. 10-1 > 9-25 > 9-9).
    const bool aGe = a.name.startsWith(QStringLiteral("GE-Proton"), Qt::CaseInsensitive);
    const bool bGe = b.name.startsWith(QStringLiteral("GE-Proton"), Qt::CaseInsensitive);
    if (aGe != bGe) return aGe;
    return compareNatural(a.name, b.name) > 0;
  });
  return runners;
}

QString resolveProtonRunner(const QString& name, const QStringList& searchRoots) {
  if (name.isEmpty() || !validProtonRunnerName(name)) return {};
  const QVector<ProtonRunner> runners = discoveredProtonRunners(searchRoots);
  for (const ProtonRunner& runner : runners) {
    if (runner.name == name) return runner.path;
  }
  return {};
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
  Plan plan;
  plan.gamemode = tools.gamemode && pick(game.gamemode, gamemodeDefault);
  plan.overlay = tools.mangohud && pick(game.mangohud, overlayDefault);
  plan.gamescope = tools.gamescope && game.gamescope == QLatin1String("on");
  if (plan.gamescope) {
    plan.gamescopeWidth = game.gamescopeWidth;
    plan.gamescopeHeight = game.gamescopeHeight;
    plan.gamescopeScaler = validScaler(game.gamescopeScaler) ? game.gamescopeScaler : QString{};
    plan.gamescopeFilter = validFilter(game.gamescopeFilter) ? game.gamescopeFilter : QString{};
    plan.gamescopeSharpness =
        (game.gamescopeSharpness >= 0 && game.gamescopeSharpness <= 20) ? game.gamescopeSharpness
                                                                        : -1;
    plan.gamescopeFpsLimit =
        (game.gamescopeFpsLimit > 0 && game.gamescopeFpsLimit <= 1000) ? game.gamescopeFpsLimit : 0;
    plan.gamescopeVrr = game.gamescopeVrr;
    plan.gamescopeHdr = game.gamescopeHdr;
  }
  plan.customArgs = game.customArgs;
  plan.customEnv = game.customEnv;
  plan.protonRunner = validProtonRunnerName(game.protonRunner) ? game.protonRunner : QString{};
  return plan;
}

Display display(const QByteArray& monitorsJson, const QString& output) {
  const auto monitors = QJsonDocument::fromJson(monitorsJson).array();
  for (const auto& value : monitors) {
    const auto monitor = value.toObject();
    if (output.isEmpty() ? !monitor.value(QStringLiteral("focused")).toBool()
                         : monitor.value(QStringLiteral("name")).toString() != output)
      continue;
    const QString preset = monitor.value(QStringLiteral("colorManagementPreset")).toString();
    const bool hdr = preset.startsWith(QStringLiteral("hdr"), Qt::CaseInsensitive) ||
                     monitor.value(QStringLiteral("hdr")).toBool();
    Display result{
        monitor.value(QStringLiteral("width")).toInt(),
        monitor.value(QStringLiteral("height")).toInt(),
        static_cast<int>(std::lround(monitor.value(QStringLiteral("refreshRate")).toDouble())),
        hdr};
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
  LaunchCommand effectiveGame = game;
  if (!plan.customArgs.isEmpty()) effectiveGame.arguments.append(plan.customArgs);

  // If the base command already uses `env KEY=VAL ... program ...` (as GOG and Battle.net
  // umu-run launches do), merge explicit custom env overrides AFTER the built-in assignments
  // so user overrides like GAMEID or PROTONPATH take precedence instead of being overwritten.
  QList<QPair<QString, QString>> remainingCustomEnv;
  if (effectiveGame.program == QLatin1String("env") && !plan.customEnv.isEmpty()) {
    int insertAt = 0;
    while (insertAt < effectiveGame.arguments.size()) {
      const QString& arg = effectiveGame.arguments.at(insertAt);
      const qsizetype eq = arg.indexOf(QLatin1Char('='));
      if (eq > 0 && validEnvKey(arg.left(eq))) {
        ++insertAt;
      } else {
        break;
      }
    }
    QStringList rebuilt;
    QSet<QString> overridden;
    for (const auto& [name, value] : plan.customEnv) {
      if (validEnvKey(name)) overridden.insert(name);
    }
    for (int i = 0; i < insertAt; ++i) {
      const QString& arg = effectiveGame.arguments.at(i);
      const QString key = arg.left(arg.indexOf(QLatin1Char('=')));
      if (!overridden.contains(key)) rebuilt.append(arg);
    }
    for (const auto& [name, value] : plan.customEnv) {
      if (validEnvKey(name)) rebuilt.append(name + QLatin1Char('=') + value);
    }
    for (int i = insertAt; i < effectiveGame.arguments.size(); ++i) {
      rebuilt.append(effectiveGame.arguments.at(i));
    }
    effectiveGame.arguments = rebuilt;
  } else {
    remainingCustomEnv = plan.customEnv;
  }

  Wrapped result{effectiveGame, environment};
  if (!mango.isEmpty()) result.environment.remove(QStringLiteral("MANGOHUD_FPS_LIMIT"));
  // MangoHud's variable alone reaches only Vulkan games; its launcher also loads the overlay
  // into OpenGL ones, as RetroArch and many emulators draw.
  QStringList inner;
  if (plan.gamemode) inner << QStringLiteral("gamemoderun");
  if (plan.overlay) inner << QStringLiteral("mangohud");
  inner << effectiveGame.program << effectiveGame.arguments;
  if (!plan.gamescope) {
    for (const auto& [name, value] : mango) result.environment.insert(name, value);
    for (const auto& [name, value] : remainingCustomEnv) {
      if (validEnvKey(name)) result.environment.insert(name, value);
    }
    if (inner.size() > effectiveGame.arguments.size() + 1)
      result.command = {inner.first(), inner.mid(1)};
    return result;
  }
  // MangoHud's layer and game env vars would otherwise apply to Gamescope itself.
  for (const auto& entry : mango) result.environment.remove(entry.first);
  QStringList arguments = buildGamescopeArgs(plan, display, statsPath);
  arguments << QStringLiteral("--");
  QList<QPair<QString, QString>> innerEnv = mango;
  for (const auto& [name, value] : remainingCustomEnv) {
    if (validEnvKey(name)) innerEnv.append({name, value});
  }
  if (!innerEnv.isEmpty()) {
    arguments << QStringLiteral("env");
    for (const auto& [name, value] : innerEnv) arguments << name + QLatin1Char('=') + value;
  }
  arguments << inner;
  result.command = {QStringLiteral("gamescope"), arguments};
  return result;
}

QString steamLaunchOptions(const Installed& tools, const Choices& choices, const Display& display) {
  if (choices.isDefault()) {
    QStringList words;
    if (tools.gamemode) words << QStringLiteral("gamemoderun");
    if (tools.mangohud) words << QStringLiteral("mangohud");
    if (words.isEmpty()) return {};
    return (words << QStringLiteral("%command%")).join(QLatin1Char(' '));
  }
  const Plan plan = resolve(choices, tools.gamemode, tools.mangohud, tools);
  QStringList words;
  QStringList envWords;
  for (const auto& [key, value] : plan.customEnv) {
    if (validEnvKey(key)) envWords << key + QLatin1Char('=') + shellQuote(value);
  }
  if (plan.gamescope) {
    words << QStringLiteral("gamescope");
    for (const QString& arg : buildGamescopeArgs(plan, display, {})) words << shellQuote(arg);
    words << QStringLiteral("--");
    if (!envWords.isEmpty()) words << QStringLiteral("env") << envWords;
  } else {
    words << envWords;
  }
  if (plan.gamemode) words << QStringLiteral("gamemoderun");
  if (plan.overlay) words << QStringLiteral("mangohud");
  if (words.isEmpty() && plan.customArgs.isEmpty()) return {};
  words << QStringLiteral("%command%");
  for (const QString& arg : plan.customArgs) words << shellQuote(arg);
  return words.join(QLatin1Char(' '));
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
