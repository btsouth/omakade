#include "tracking/LauncherInstalls.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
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
      QStringLiteral("/usr"),   QStringLiteral("/bin"),  QStringLiteral("/sbin"),
      QStringLiteral("/lib"),   QStringLiteral("/lib64"), QStringLiteral("/opt"),
      QStringLiteral("/var"),   QStringLiteral("/tmp"),  QStringLiteral("/run"),
      QStringLiteral("/etc"),   QStringLiteral("/proc"), QStringLiteral("/sys"),
      QStringLiteral("/dev"),   QStringLiteral("/mnt"),  QStringLiteral("/media"),
      QStringLiteral("/data"),  QStringLiteral("/home"), QStringLiteral("/root"),
      QStringLiteral("/usr/bin"), QStringLiteral("/usr/local"), QStringLiteral("/usr/local/bin"),
  };
  if (kSystemRoots.contains(clean)) return false;
  if (!home.isEmpty()) {
    if (clean == home || clean == home + QStringLiteral("/.wine") ||
        clean == home + QStringLiteral("/Games") ||
        clean == home + QStringLiteral("/GOG Games") ||
        clean == home + QStringLiteral("/.local") ||
        clean == home + QStringLiteral("/.local/share") ||
        clean == home + QStringLiteral("/.local/share/wineprefixes") ||
        clean == home + QStringLiteral("/.local/share/bottles") ||
        clean == home + QStringLiteral("/.local/share/bottles/bottles")) {
      return false;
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
      const QString workDir = obj.value(QStringLiteral("workingDirectory")).toString();
      if (id.isEmpty() || exe.isEmpty()) continue;
      records.append({
          .source = QStringLiteral("Manual"),
          .sessionKey = id,
          .title = obj.value(QStringLiteral("title")).toString(id),
          .installPath = workDir,
          .executablePath = exe,
          .winePrefix = {},
      });
    }
  }

  // Native Ports and Kyty (LauncherGameModel tables)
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
      const QString installPath = obj.value(QStringLiteral("installPath")).toString();
      const QString exe = obj.value(QStringLiteral("executable")).toString(
          obj.value(QStringLiteral("executablePath")).toString());
      const QString sessionKey = keyById ? id : (!installPath.isEmpty() ? installPath : id);
      if (sessionKey.isEmpty() || (exe.isEmpty() && installPath.isEmpty())) continue;
      records.append({
          .source = source,
          .sessionKey = sessionKey,
          .title = title.isEmpty() ? id : title,
          .installPath = installPath,
          .executablePath = exe,
          .winePrefix = {},
      });
    }
    return true;
  };
  if (!readLauncherTable(QStringLiteral("native_port_games"), QStringLiteral("Ports"), true))
    return std::nullopt;
  if (!readLauncherTable(QStringLiteral("kyty_games"), QStringLiteral("Kyty"), false))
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

  struct Prepared {
    const Record* record = nullptr;
    QString canonicalExe;
    QString canonicalInstall;
    QString normalizedPrefix;
  };
  QVector<Prepared> prepared;
  prepared.reserve(records.size());
  QHash<QString, int> prefixCounts;
  QHash<QString, int> exeCounts;
  for (const Record& rec : records) {
    Prepared item;
    item.record = &rec;
    if (!rec.executablePath.isEmpty()) {
      const QString exe = cleanCanonical(rec.executablePath);
      if (!exe.isEmpty() && exe.startsWith(QLatin1Char('/'))) {
        item.canonicalExe = exe;
        exeCounts[exe] += 1;
      }
    }
    if (isSafeMatchRoot(rec.installPath)) {
      item.canonicalInstall = cleanCanonical(rec.installPath);
    }
    if (!rec.winePrefix.isEmpty()) {
      const QString norm = normalizePrefix(rec.winePrefix);
      if (isSafeMatchRoot(norm)) {
        item.normalizedPrefix = norm;
        prefixCounts[norm] += 1;
      }
    }
    if (!item.canonicalExe.isEmpty() || !item.canonicalInstall.isEmpty() ||
        !item.normalizedPrefix.isEmpty()) {
      prepared.append(std::move(item));
    }
  }

  QVector<SessionMatch> matches;
  QSet<QString> matchedGames;
  for (const ProcessSnapshot& process : processes) {
    if (process.pid <= 0 || claimedPids.contains(process.pid)) continue;
    if (ProcFs::isLauncherProcess(process) || ProcFs::isGamescopeHelper(process)) continue;

    const QString exePath = cleanCanonical(process.exePath);
    const QString winUnixPath = windowsProgramUnixPath(process);
    const QString procPrefix =
        process.winePrefix.isEmpty() ? QString{} : normalizePrefix(process.winePrefix);

    const Record* winner = nullptr;

    // 1. Unique exact executable match (native or Wine Windows executable).
    {
      QVector<const Record*> hits;
      for (const Prepared& item : prepared) {
        if (item.canonicalExe.isEmpty() || exeCounts.value(item.canonicalExe) != 1) continue;
        if ((!exePath.isEmpty() && exePath == item.canonicalExe) ||
            (!winUnixPath.isEmpty() &&
             winUnixPath.compare(item.canonicalExe, Qt::CaseInsensitive) == 0)) {
          hits.append(item.record);
        }
      }
      if (hits.size() == 1) winner = hits.first();
    }

    // 2. Deepest unique install-directory match (from native exe or Windows program path).
    if (winner == nullptr) {
      qsizetype bestDepth = -1;
      QVector<const Record*> bestHits;
      for (const Prepared& item : prepared) {
        if (item.canonicalInstall.isEmpty()) continue;
        const bool nativeHit = !exePath.isEmpty() &&
                               pathWithin(exePath, item.canonicalInstall, Qt::CaseSensitive);
        const bool winHit = !winUnixPath.isEmpty() &&
                            pathWithin(winUnixPath, item.canonicalInstall, Qt::CaseInsensitive);
        if (!nativeHit && !winHit) continue;
        const qsizetype depth = item.canonicalInstall.size();
        if (depth > bestDepth) {
          bestDepth = depth;
          bestHits = {item.record};
        } else if (depth == bestDepth) {
          bestHits.append(item.record);
        }
      }
      if (bestHits.size() == 1) winner = bestHits.first();
    }

    // 3. Unique game-specific Wine prefix match (never shared prefixes like Battle.net or ~/.wine).
    if (winner == nullptr && !procPrefix.isEmpty() && prefixCounts.value(procPrefix) == 1 &&
        !winUnixPath.isEmpty()) {
      for (const Prepared& item : prepared) {
        if (item.normalizedPrefix == procPrefix) {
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
