#include "tracking/LauncherInstalls.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>

#include <algorithm>

namespace LauncherInstalls {
namespace {

QString cleanCanonical(const QString& raw) {
  const QString trimmed = raw.trimmed();
  if (trimmed.isEmpty()) return {};
  QString expanded = trimmed;
  if (expanded.startsWith(QStringLiteral("~/"))) {
    expanded = QDir::homePath() + expanded.mid(1);
  }
  const QFileInfo info(expanded);
  const QString canonical = info.canonicalFilePath();
  return QDir::cleanPath(canonical.isEmpty() ? expanded : canonical);
}

bool tableExists(const QSqlDatabase& database, const QString& table) {
  QSqlQuery q(database);
  q.prepare(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?"));
  q.addBindValue(table);
  return q.exec() && q.next();
}

bool columnExists(const QSqlDatabase& database, const QString& table, const QString& column) {
  QSqlQuery q(database);
  if (!q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) return false;
  while (q.next()) {
    if (q.value(1).toString() == column) return true;
  }
  return false;
}

// Extracts only the Unix/Windows executable path from a process's arguments, never copying
// or returning credential flags such as -AUTH_PASSWORD or -epicusername.
QString windowsProgramUnixPath(const ProcessSnapshot& process) {
  QString winArg;
  for (const QString& arg : process.arguments) {
    if (ProcFs::isWindowsProgram(arg)) {
      winArg = arg;
      break;
    }
  }
  if (winArg.size() < 3) return {};
  const QChar drive = winArg.at(0).toUpper();
  QString rest = winArg.mid(2);
  rest.replace(QLatin1Char('\\'), QLatin1Char('/'));
  if (!rest.startsWith(QLatin1Char('/'))) rest.prepend(QLatin1Char('/'));
  if (drive == QLatin1Char('Z')) {
    return QDir::cleanPath(rest);
  }
  if (drive == QLatin1Char('C') && !process.winePrefix.isEmpty()) {
    return QDir::cleanPath(process.winePrefix + QStringLiteral("/drive_c") + rest);
  }
  return {};
}

bool pathWithin(const QString& path, const QString& root, Qt::CaseSensitivity cs) {
  if (path.isEmpty() || root.isEmpty()) return false;
  if (path.compare(root, cs) == 0) return true;
  const QString prefix = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
  return path.startsWith(prefix, cs);
}

bool isSensitiveFlag(const QString& lower) {
  return lower.startsWith(QStringLiteral("-auth_password")) ||
         lower.startsWith(QStringLiteral("-auth_login")) ||
         lower.startsWith(QStringLiteral("-auth_type")) ||
         lower.startsWith(QStringLiteral("-epicusername")) ||
         lower.startsWith(QStringLiteral("-epicuserid")) ||
         lower.startsWith(QStringLiteral("--auth-password")) ||
         lower.startsWith(QStringLiteral("--exchange-code")) ||
         lower.startsWith(QStringLiteral("-exchange_code"));
}

} // namespace

bool isSafeMatchRoot(const QString& path) {
  const QString clean = cleanCanonical(path);
  if (clean.isEmpty() || !clean.startsWith(QLatin1Char('/'))) return false;
  if (clean == QLatin1String("/")) return false;

  const QString home = cleanCanonical(QDir::homePath());
  static const QSet<QString> kSystemRoots = {
      QStringLiteral("/usr"),
      QStringLiteral("/bin"),
      QStringLiteral("/sbin"),
      QStringLiteral("/lib"),
      QStringLiteral("/lib64"),
      QStringLiteral("/opt"),
      QStringLiteral("/var"),
      QStringLiteral("/tmp"),
      QStringLiteral("/run"),
      QStringLiteral("/etc"),
      QStringLiteral("/proc"),
      QStringLiteral("/sys"),
      QStringLiteral("/dev"),
      QStringLiteral("/mnt"),
      QStringLiteral("/media"),
      QStringLiteral("/data"),
      QStringLiteral("/home"),
      QStringLiteral("/root"),
      QStringLiteral("/usr/bin"),
      QStringLiteral("/usr/sbin"),
      QStringLiteral("/usr/lib"),
      QStringLiteral("/usr/lib64"),
      QStringLiteral("/usr/libexec"),
      QStringLiteral("/usr/share"),
      QStringLiteral("/usr/local"),
      QStringLiteral("/usr/local/bin"),
      QStringLiteral("/usr/local/sbin"),
      QStringLiteral("/usr/local/lib"),
      QStringLiteral("/usr/local/share"),
      QStringLiteral("/snap"),
      QStringLiteral("/snap/bin"),
      QStringLiteral("/var/lib/flatpak/exports/bin"),
      QStringLiteral("/app"),
      QStringLiteral("/app/bin"),
  };
  if (kSystemRoots.contains(clean)) return false;
  static const QStringList kSystemSubtreePrefixes = {
      QStringLiteral("/bin/"),         QStringLiteral("/sbin/"),
      QStringLiteral("/usr/bin/"),     QStringLiteral("/usr/sbin/"),
      QStringLiteral("/usr/local/bin/"), QStringLiteral("/usr/local/sbin/"),
      QStringLiteral("/lib/"),         QStringLiteral("/lib64/"),
      QStringLiteral("/usr/lib/"),     QStringLiteral("/usr/lib64/"),
      QStringLiteral("/usr/libexec/"), QStringLiteral("/usr/share/"),
      QStringLiteral("/etc/"),         QStringLiteral("/proc/"),
      QStringLiteral("/sys/"),         QStringLiteral("/dev/"),
      QStringLiteral("/var/"),
  };
  for (const QString& prefix : kSystemSubtreePrefixes) {
    if (clean.startsWith(prefix)) return false;
  }
  const auto matchesSharedDir = [&](const QString& candidate) -> bool {
    const QString trimmed = candidate.trimmed();
    if (trimmed.isEmpty() ||
        (!trimmed.startsWith(QLatin1Char('/')) && !trimmed.startsWith(QStringLiteral("~/")))) {
      return false;
    }
    return clean == QDir::cleanPath(trimmed) || clean == cleanCanonical(trimmed);
  };
  if (!home.isEmpty()) {
    static const QStringList kHomeSharedSubdirs = {
        QStringLiteral(""),
        QStringLiteral("/bin"),
        QStringLiteral("/.wine"),
        QStringLiteral("/Games"),
        QStringLiteral("/GOG Games"),
        QStringLiteral("/Applications"),
        QStringLiteral("/AppImages"),
        QStringLiteral("/Desktop"),
        QStringLiteral("/Documents"),
        QStringLiteral("/Downloads"),
        QStringLiteral("/.local"),
        QStringLiteral("/.local/bin"),
        QStringLiteral("/.local/sbin"),
        QStringLiteral("/.local/lib"),
        QStringLiteral("/.local/libexec"),
        QStringLiteral("/.local/opt"),
        QStringLiteral("/.local/share"),
        QStringLiteral("/.local/share/applications"),
        QStringLiteral("/.local/share/flatpak"),
        QStringLiteral("/.local/share/wineprefixes"),
        QStringLiteral("/.local/share/bottles"),
        QStringLiteral("/.local/share/bottles/bottles"),
        QStringLiteral("/.local/state"),
        QStringLiteral("/.config"),
        QStringLiteral("/.cache"),
        QStringLiteral("/.cargo/bin"),
        QStringLiteral("/.nix-profile/bin"),
    };
    for (const QString& subdir : kHomeSharedSubdirs) {
      if (matchesSharedDir(home + subdir)) return false;
    }
  }
  for (const char* envVar :
       {"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) {
    if (matchesSharedDir(qEnvironmentVariable(envVar))) return false;
  }
  const QString pathEnv = qEnvironmentVariable("PATH");
  if (!pathEnv.isEmpty()) {
    for (const QString& entry : pathEnv.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
      if (matchesSharedDir(entry)) return false;
    }
  }
  const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
  // Reject top-level mount points like /mnt/drive or /run/media/user.
  if (parts.size() < 2) return false;
  if ((parts.first() == QLatin1String("mnt") || parts.first() == QLatin1String("media")) &&
      parts.size() <= 2) {
    return false;
  }
  if (parts.size() <= 3 && parts.first() == QLatin1String("run") &&
      parts.at(1) == QLatin1String("media")) {
    return false;
  }
  return true;
}

QString normalizePrefix(const QString& prefix) {
  QString clean = cleanCanonical(prefix);
  if (clean.endsWith(QStringLiteral("/pfx"))) {
    clean.chop(4);
  }
  return QDir::cleanPath(clean);
}

QStringList redactArguments(const QStringList& arguments) {
  QStringList safe;
  safe.reserve(arguments.size());
  bool redactNext = false;
  for (const QString& arg : arguments) {
    if (redactNext) {
      safe.append(QStringLiteral("<redacted>"));
      redactNext = false;
      continue;
    }
    const QString lower = arg.toLower();
    if (isSensitiveFlag(lower)) {
      const qsizetype eq = arg.indexOf(QLatin1Char('='));
      if (eq > 0) {
        safe.append(arg.left(eq + 1) + QStringLiteral("<redacted>"));
      } else {
        safe.append(arg);
        redactNext = true;
      }
      continue;
    }
    safe.append(arg);
  }
  return safe;
}

std::optional<QVector<Record>> read(const QSqlDatabase& database) {
  if (!database.isOpen()) return std::nullopt;
  QVector<Record> records;

  // Heroic & direct GOG
  if (tableExists(database, QStringLiteral("heroic_games"))) {
    const bool hasPrefix = columnExists(database, QStringLiteral("heroic_games"), QStringLiteral("wine_prefix"));
    const bool hasInstalled = columnExists(database, QStringLiteral("heroic_games"), QStringLiteral("installed"));
    QSqlQuery q(database);
    const QString sql = QStringLiteral("SELECT runner, name, directory, %1 FROM heroic_games "
                                       "WHERE observed_at > 0 %2 AND directory <> ''")
                            .arg(hasPrefix ? QStringLiteral("COALESCE(wine_prefix, '')")
                                           : QStringLiteral("''"),
                                 hasInstalled ? QStringLiteral("AND installed = 1") : QString{});
    if (!q.exec(sql)) return std::nullopt;
    while (q.next()) {
      const QString runner = q.value(0).toString();
      const QString dir = q.value(2).toString();
      records.append({
          .source = runner == QLatin1String("gog-direct") ? QStringLiteral("GOG")
                                                          : QStringLiteral("Heroic"),
          .sessionKey = dir,
          .title = q.value(1).toString(),
          .installPath = dir,
          .executablePath = {},
          .extraExecutables = {},
          .launchArguments = {},
          .winePrefix = q.value(3).toString(),
      });
    }
  }

  // Lutris
  if (tableExists(database, QStringLiteral("lutris_games"))) {
    const bool hasPrefix = columnExists(database, QStringLiteral("lutris_games"), QStringLiteral("wine_prefix"));
    QSqlQuery q(database);
    const QString sql = QStringLiteral("SELECT name, COALESCE(directory, ''), %1 FROM lutris_games "
                                       "WHERE observed_at > 0")
                            .arg(hasPrefix ? QStringLiteral("COALESCE(wine_prefix, '')")
                                           : QStringLiteral("''"));
    if (!q.exec(sql)) return std::nullopt;
    while (q.next()) {
      const QString dir = q.value(1).toString();
      const QString prefix = q.value(2).toString();
      if (dir.isEmpty() && prefix.isEmpty()) continue;
      records.append({
          .source = QStringLiteral("Lutris"),
          .sessionKey = !dir.isEmpty() ? dir : prefix,
          .title = q.value(0).toString(),
          .installPath = dir,
          .executablePath = {},
          .extraExecutables = {},
          .launchArguments = {},
          .winePrefix = prefix,
      });
    }
  }

  // Faugus
  if (tableExists(database, QStringLiteral("faugus_games"))) {
    const bool hasPrefix = columnExists(database, QStringLiteral("faugus_games"), QStringLiteral("wine_prefix"));
    QSqlQuery q(database);
    const QString sql =
        QStringLiteral("SELECT name, COALESCE(executable_path, ''), %1 FROM faugus_games "
                       "WHERE observed_at > 0")
            .arg(hasPrefix ? QStringLiteral("COALESCE(wine_prefix, '')") : QStringLiteral("''"));
    if (!q.exec(sql)) return std::nullopt;
    while (q.next()) {
      const QString exe = q.value(1).toString();
      const QString prefix = q.value(2).toString();
      if (exe.isEmpty() && prefix.isEmpty()) continue;
      const QString parentDir = exe.isEmpty() ? QString{} : QFileInfo(exe).absolutePath();
      records.append({
          .source = QStringLiteral("Faugus"),
          .sessionKey = !exe.isEmpty() ? exe : prefix,
          .title = q.value(0).toString(),
          .installPath = parentDir,
          .executablePath = exe,
          .extraExecutables = {},
          .launchArguments = {},
          .winePrefix = prefix,
      });
    }
  }

  // Battle.net
  if (tableExists(database, QStringLiteral("battlenet_games"))) {
    QSqlQuery q(database);
    if (!q.exec(QStringLiteral("SELECT name, COALESCE(install_path, ''), COALESCE(wine_prefix, '') "
                               "FROM battlenet_games WHERE observed_at > 0"))) {
      return std::nullopt;
    }
    while (q.next()) {
      const QString dir = q.value(1).toString();
      const QString prefix = q.value(2).toString();
      if (dir.isEmpty()) continue;
      records.append({
          .source = QStringLiteral("Battle.net"),
          .sessionKey = dir,
          .title = q.value(0).toString(),
          .installPath = dir,
          .executablePath = {},
          .extraExecutables = {},
          .launchArguments = {},
          .winePrefix = prefix,
      });
    }
  }

  // Manual games (sessionKey is canonical manual id)
  if (tableExists(database, QStringLiteral("manual_games"))) {
    QSqlQuery q(database);
    if (!q.exec(QStringLiteral("SELECT id, entry FROM manual_games WHERE active = 1"))) {
      return std::nullopt;
    }
    while (q.next()) {
      const QString id = q.value(0).toString();
      const QJsonObject obj = QJsonDocument::fromJson(q.value(1).toByteArray()).object();
      const QString exe = obj.value(QStringLiteral("executable")).toString();
      const QString workDir = obj.value(QStringLiteral("directory")).toString();
      QStringList args;
      for (const QJsonValue& v : obj.value(QStringLiteral("arguments")).toArray()) {
        const QString s = v.toString();
        if (!s.isEmpty()) args.append(s);
      }
      if (id.isEmpty() || exe.isEmpty()) continue;
      records.append({
          .source = QStringLiteral("Manual"),
          .sessionKey = id,
          .title = obj.value(QStringLiteral("title")).toString(id),
          .installPath = workDir,
          .executablePath = exe,
          .extraExecutables = {},
          .launchArguments = args,
          .winePrefix = {},
      });
    }
  }

  // Native Ports and Kyty (LauncherGameModel tables store "path" for install/content location)
  const auto readLauncherTable = [&](const QString& table, const QString& source, bool keyById) {
    if (!tableExists(database, table)) return true;
    QSqlQuery q(database);
    if (!q.exec(QStringLiteral("SELECT game_id, record FROM %1 WHERE observed_at > 0").arg(table))) {
      return false;
    }
    while (q.next()) {
      const QString id = q.value(0).toString();
      const QJsonObject obj = QJsonDocument::fromJson(q.value(1).toByteArray()).object();
      const QString title = obj.value(QStringLiteral("title")).toString();
      const QString path = obj.value(QStringLiteral("path")).toString();
      const QString directory = obj.value(QStringLiteral("directory")).toString();
      const QString exe = obj.value(QStringLiteral("executable")).toString(
          obj.value(QStringLiteral("executablePath")).toString());
      QStringList extraExes;
      for (const QJsonValue& v : obj.value(QStringLiteral("matchExecutables")).toArray()) {
        const QString s = v.toString();
        if (!s.isEmpty()) extraExes.append(s);
      }
      QStringList args;
      for (const QJsonValue& v : obj.value(QStringLiteral("arguments")).toArray()) {
        const QString s = v.toString();
        if (!s.isEmpty()) args.append(s);
      }
      // For Ports, `path` often holds the desktop entry's executable (which may be a wrapper
      // script or `/bin/bash`). Prefer `directory` as the folder root, or only use `path` when
      // it is actually a directory distinct from the executable.
      QString installDir = path;
      if (source == QLatin1String("Ports")) {
        if (!directory.isEmpty()) {
          installDir = directory;
        } else if (!path.isEmpty() && path != exe &&
                   (!QFileInfo::exists(path) || QFileInfo(path).isDir())) {
          installDir = path;
        } else {
          installDir.clear();
        }
      }
      const QString sessionKey = keyById ? id : (!path.isEmpty() ? path : id);
      if (sessionKey.isEmpty() || (exe.isEmpty() && extraExes.isEmpty() && installDir.isEmpty())) {
        continue;
      }
      records.append({
          .source = source,
          .sessionKey = sessionKey,
          .title = title.isEmpty() ? id : title,
          .installPath = installDir,
          .executablePath = exe,
          .extraExecutables = extraExes,
          .launchArguments = args,
          .winePrefix = {},
      });
    }
    return true;
  };
  if (!readLauncherTable(QStringLiteral("native_port_games"), QStringLiteral("Ports"), true))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("kyty_games"), QStringLiteral("Kyty"), false))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("minecraft_games"), QStringLiteral("Minecraft"), true))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("geforcenow_games"), QStringLiteral("GeForce NOW"), true))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("bottles_games"), QStringLiteral("Bottles"), true))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("itch_games"), QStringLiteral("Itch.io"), true))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("scummvm_games"), QStringLiteral("ScummVM"), true))
    return std::nullopt;

  return records;
}

QString title(const QSqlDatabase& database, const QString& source, const QString& sessionKey) {
  if (!database.isOpen() || source.isEmpty() || sessionKey.isEmpty()) return {};
  const auto records = read(database);
  if (!records) return {};
  for (const Record& rec : *records) {
    if (rec.source == source && rec.sessionKey == sessionKey && !rec.title.isEmpty()) {
      return rec.title;
    }
  }
  return {};
}

QVector<SessionMatch> matchProcesses(const QVector<ProcessSnapshot>& processes,
                                     const QVector<Record>& records,
                                     const QSet<qint64>& claimedPids) {
  if (processes.isEmpty() || records.isEmpty()) return {};

  const auto isSharedInterpreterOrRunner = [](const QString& executablePath) -> bool {
    const QString name = QFileInfo(executablePath).fileName().toLower();
    static const QRegularExpression shared(QStringLiteral(
        "^(sh|ash|bash|zsh|dash|ksh|mksh|csh|tcsh|fish|env|python[0-9.]*|perl[0-9.]*|"
        "ruby[0-9.]*|node|nodejs|lua[0-9.]*|luajit|java|javaw|wine|wine64|wine-preloader|"
        "wine64-preloader|proton|umu-run|flatpak|flatpak-spawn|steam-run|gamemoderun|"
        "mangohud|gamescope|bottles-cli|heroic|lutris|faugus-launcher|kyty_emulator|"
        "prismlauncher|minecraft-launcher|scummvm)$"));
    return shared.match(name).hasMatch();
  };

  struct Prepared {
    const Record* record = nullptr;
    QStringList canonicalExes;
    QString launchExe;
    QString canonicalInstall;
    QStringList declaredArgPaths;
    QString normalizedPrefix;
    QString flatpakAppId;
    bool scummvmTarget = false;
  };
  QVector<Prepared> prepared;
  prepared.reserve(records.size());
  QHash<QString, int> prefixCounts;
  QHash<QString, int> exeCounts;
  QHash<QString, int> argPathCounts;
  for (const Record& rec : records) {
    Prepared item;
    item.record = &rec;
    const auto addCandidateExe = [&](const QString& rawExe) {
      if (rawExe.isEmpty()) return;
      const QString exe = cleanCanonical(rawExe);
      if (exe.isEmpty() || !exe.startsWith(QLatin1Char('/')) || isSharedInterpreterOrRunner(exe)) {
        return;
      }
      if (!item.canonicalExes.contains(exe)) {
        item.canonicalExes.append(exe);
        exeCounts[exe] += 1;
      }
    };
    if (!rec.executablePath.isEmpty()) {
      const QString exe = cleanCanonical(rec.executablePath);
      if (!exe.isEmpty() && exe.startsWith(QLatin1Char('/'))) {
        item.launchExe = exe;
      }
      addCandidateExe(rec.executablePath);
    }
    for (const QString& extra : rec.extraExecutables) {
      addCandidateExe(extra);
    }
    if (!rec.installPath.isEmpty() && isSafeMatchRoot(rec.installPath) &&
        !isSharedInterpreterOrRunner(rec.installPath)) {
      const QString cleanedInstall = cleanCanonical(rec.installPath);
      const bool existsAsNonDir =
          QFileInfo::exists(cleanedInstall) && !QFileInfo(cleanedInstall).isDir();
      const bool sameAsLaunchExe = !item.launchExe.isEmpty() && cleanedInstall == item.launchExe;
      if (!existsAsNonDir && !sameAsLaunchExe) {
        item.canonicalInstall = cleanedInstall;
      }
    }
    for (const QString& rawArg : rec.launchArguments) {
      const QString trimmed = rawArg.trimmed();
      if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('-'))) continue;
      QString resolved;
      if (trimmed.startsWith(QLatin1Char('/')) || trimmed.startsWith(QStringLiteral("~/"))) {
        resolved = cleanCanonical(trimmed);
      } else if (!rec.installPath.isEmpty() &&
                 (trimmed.contains(QLatin1Char('/')) || trimmed.contains(QLatin1Char('.')))) {
        resolved = cleanCanonical(QDir(rec.installPath).filePath(trimmed));
      }
      if (!resolved.isEmpty() && isSafeMatchRoot(resolved) &&
          !item.declaredArgPaths.contains(resolved)) {
        item.declaredArgPaths.append(resolved);
        argPathCounts[resolved] += 1;
      }
    }
    if (!rec.winePrefix.isEmpty()) {
      const QString norm = normalizePrefix(rec.winePrefix);
      if (isSafeMatchRoot(norm)) {
        item.normalizedPrefix = norm;
        prefixCounts[norm] += 1;
      }
    }
    if (rec.source == QLatin1String("GeForce NOW") &&
        (rec.launchArguments.contains(QStringLiteral("com.nvidia.geforcenow")) ||
         rec.sessionKey.contains(QStringLiteral("com.nvidia.geforcenow")))) {
      item.flatpakAppId = QStringLiteral("com.nvidia.geforcenow");
    }
    if (rec.source == QLatin1String("ScummVM") && !rec.launchArguments.isEmpty()) {
      const QString targetId = rec.launchArguments.constLast();
      if (!targetId.isEmpty() && !targetId.startsWith(QLatin1Char('-'))) {
        item.scummvmTarget = true;
        if (rec.launchArguments.contains(QStringLiteral("org.scummvm.ScummVM")) ||
            rec.sessionKey.startsWith(QStringLiteral("scummvm:flatpak:"))) {
          item.flatpakAppId = QStringLiteral("org.scummvm.ScummVM");
        }
      }
    }
    if (!item.canonicalExes.isEmpty() || !item.canonicalInstall.isEmpty() ||
        !item.declaredArgPaths.isEmpty() || !item.normalizedPrefix.isEmpty() ||
        !item.flatpakAppId.isEmpty() || item.scummvmTarget) {
      prepared.append(std::move(item));
    }
  }

  const auto isWineOrLauncherHelper = [](const ProcessSnapshot& process,
                                         const QString& winUnixPath) -> bool {
    const QString commLower = process.comm.toLower();
    const QString winName = QFileInfo(winUnixPath).fileName().toLower();
    static const QSet<QString> helpers{
        QStringLiteral("wineserver"),      QStringLiteral("wineboot.exe"),
        QStringLiteral("services.exe"),    QStringLiteral("winedevice.exe"),
        QStringLiteral("plugplay.exe"),    QStringLiteral("svchost.exe"),
        QStringLiteral("explorer.exe"),    QStringLiteral("rpcss.exe"),
        QStringLiteral("conhost.exe"),     QStringLiteral("tabtip.exe"),
        QStringLiteral("start.exe"),       QStringLiteral("rundll32.exe"),
        QStringLiteral("steam.exe"),       QStringLiteral("agent.exe"),
        QStringLiteral("battle.net.exe"),  QStringLiteral("blizzarderror.exe"),
        QStringLiteral("blizzardbrowser.exe"), QStringLiteral("crashhandler.exe"),
    };
    return helpers.contains(commLower) || (!winName.isEmpty() && helpers.contains(winName));
  };

  QVector<SessionMatch> matches;
  QSet<QString> matchedGames;
  for (const ProcessSnapshot& process : processes) {
    if (process.pid <= 0 || claimedPids.contains(process.pid)) continue;
    if (ProcFs::isLauncherProcess(process) || ProcFs::isGamescopeHelper(process)) continue;

    const QString exePath = cleanCanonical(process.exePath);
    const QString winUnixPath = windowsProgramUnixPath(process);
    if (isWineOrLauncherHelper(process, winUnixPath)) continue;
    const QString procPrefix =
        process.winePrefix.isEmpty() ? QString{} : normalizePrefix(process.winePrefix);

    const Record* winner = nullptr;

    // 1. Unique exact executable match (native, wrapper-discovered Port binary, or Wine
    // Windows executable), refusing generic shells, interpreters, and shared runners.
    {
      QVector<const Record*> hits;
      for (const Prepared& item : prepared) {
        // ScummVM requires matching the explicit target ID argument in step 2 so the idle
        // launcher or another target never claims a single cached ScummVM game.
        if (item.record->source == QLatin1String("ScummVM")) continue;
        bool matched = false;
        for (const QString& candidateExe : item.canonicalExes) {
          if (exeCounts.value(candidateExe) != 1) continue;
          if ((!exePath.isEmpty() && exePath == candidateExe) ||
              (!winUnixPath.isEmpty() &&
               winUnixPath.compare(candidateExe, Qt::CaseInsensitive) == 0)) {
            matched = true;
            break;
          }
        }
        if (matched) hits.append(item.record);
      }
      if (hits.size() == 1) winner = hits.first();
    }

    // 2. Deepest unique install-directory match (from a non-shared native exe or Windows
    // program path) or explicit known-command argument match (Kyty emulator running a PS4
    // content folder, or Manual/Port launcher running its declared script argument).
    if (winner == nullptr) {
      qsizetype bestDepth = -1;
      QVector<const Record*> bestHits;
      const bool isKytyProc =
          !exePath.isEmpty() && QFileInfo(exePath).fileName().toLower().contains(QLatin1String("kyty"));
      const QString exeBase = QFileInfo(exePath).fileName().toLower();
      const bool isJavaProc = exeBase == QLatin1String("java") || exeBase == QLatin1String("javaw");
      const bool isScummvmProc = exeBase == QLatin1String("scummvm");
      for (const Prepared& item : prepared) {
        const bool nativeHit = !item.canonicalInstall.isEmpty() && !exePath.isEmpty() &&
                               !isSharedInterpreterOrRunner(exePath) &&
                               pathWithin(exePath, item.canonicalInstall, Qt::CaseSensitive);
        const bool winHit = !item.canonicalInstall.isEmpty() && !winUnixPath.isEmpty() &&
                            pathWithin(winUnixPath, item.canonicalInstall, Qt::CaseInsensitive);
        bool argHit = false;
        qsizetype hitDepth = item.canonicalInstall.size();
        if (!nativeHit && !winHit) {
          if (item.record->source == QLatin1String("Kyty") && isKytyProc &&
              !item.canonicalInstall.isEmpty()) {
            for (int a = 1; a < process.arguments.size(); ++a) {
              const QString& arg = process.arguments.at(a);
              if (!arg.startsWith(QLatin1Char('/'))) continue;
              if (pathWithin(cleanCanonical(arg), item.canonicalInstall, Qt::CaseSensitive)) {
                argHit = true;
                break;
              }
            }
          } else if (item.record->source == QLatin1String("GeForce NOW") &&
                     !item.flatpakAppId.isEmpty() &&
                     process.flatpakAppId == item.flatpakAppId) {
            argHit = true;
            hitDepth = item.flatpakAppId.size();
          } else if (item.record->source == QLatin1String("Minecraft") && isJavaProc &&
                     !item.canonicalInstall.isEmpty()) {
            // Dedicated Minecraft/Prism Java matcher: require the Java command line to
            // reference this instance's canonical folder with strict path boundaries so
            // sibling directories (e.g. FooBar vs Foo) and unrelated Java apps never match.
            const QString prefix = item.canonicalInstall + QLatin1Char('/');
            for (int a = 1; a < process.arguments.size(); ++a) {
              const QString& arg = process.arguments.at(a);
              const qsizetype eq = arg.indexOf(QLatin1Char('='));
              const QString val = eq >= 0 ? arg.mid(eq + 1) : arg;
              if (val == item.canonicalInstall || val.startsWith(prefix)) {
                argHit = true;
                break;
              }
            }
          } else if (item.scummvmTarget && isScummvmProc &&
                     !item.record->launchArguments.isEmpty()) {
            const bool recIsFlatpak = !item.flatpakAppId.isEmpty();
            const bool procIsFlatpak =
                process.flatpakAppId == QLatin1String("org.scummvm.ScummVM");
            const QString targetId = item.record->launchArguments.constLast();
            if (recIsFlatpak == procIsFlatpak && !targetId.isEmpty() &&
                !targetId.startsWith(QLatin1Char('-')) &&
                process.arguments.contains(targetId)) {
              argHit = true;
              // Use targetId length (not install path length) so multiple configs sharing
              // the same target ID tie and are rejected as ambiguous.
              hitDepth = targetId.size();
            }
          } else if ((item.record->source == QLatin1String("Manual") ||
                      item.record->source == QLatin1String("Ports")) &&
                     !item.launchExe.isEmpty() && !exePath.isEmpty() &&
                     exePath == item.launchExe && !item.declaredArgPaths.isEmpty()) {
            for (int a = 1; a < process.arguments.size(); ++a) {
              const QString& arg = process.arguments.at(a);
              if (!arg.startsWith(QLatin1Char('/'))) continue;
              const QString cleanedArg = cleanCanonical(arg);
              if (item.declaredArgPaths.contains(cleanedArg) &&
                  argPathCounts.value(cleanedArg) == 1) {
                argHit = true;
                hitDepth = std::max(hitDepth, cleanedArg.size());
                break;
              }
            }
          }
        }
        if (!nativeHit && !winHit && !argHit) continue;
        if (hitDepth > bestDepth) {
          bestDepth = hitDepth;
          bestHits = {item.record};
        } else if (hitDepth == bestDepth) {
          bestHits.append(item.record);
        }
      }
      if (bestHits.size() == 1) winner = bestHits.first();
    }

    // 3. Unique game-specific Wine prefix match (never shared-launcher prefixes like Battle.net
    // or ~/.wine, even if only one game is currently installed inside that prefix).
    if (winner == nullptr && !procPrefix.isEmpty() && prefixCounts.value(procPrefix) == 1 &&
        !winUnixPath.isEmpty()) {
      for (const Prepared& item : prepared) {
        if (item.normalizedPrefix == procPrefix &&
            item.record->source != QLatin1String("Battle.net")) {
          winner = item.record;
          break;
        }
      }
    }

    if (winner == nullptr) continue;
    const QString gameKey = winner->source + QLatin1Char('|') + winner->sessionKey;
    if (matchedGames.contains(gameKey)) continue;
    matchedGames.insert(gameKey);

    SessionMatch match;
    match.pid = process.pid;
    match.procStart = process.procStart;
    match.emulator = winner->source;
    match.gamePath = winner->sessionKey;
    match.handsOver = usesExternalStopper(winner->source) || winner->source == QLatin1String("GOG");
    matches.append(std::move(match));
  }
  return matches;
}

bool usesExternalStopper(const QString& source) {
  return source == QLatin1String("Heroic") || source == QLatin1String("Lutris") ||
         source == QLatin1String("Faugus") || source == QLatin1String("Battle.net");
}

} // namespace LauncherInstalls
