#include "sources/minecraft/MinecraftScanner.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStandardPaths>

namespace {
constexpr qint64 kMaxConfigBytes = 256 * 1024;
constexpr qint64 kMaxProfilesBytes = 2 * 1024 * 1024;
constexpr int kMaxInstances = 500;

QHash<QString, QString> parseSimpleIni(const QByteArray& bytes) {
  QHash<QString, QString> out;
  for (const QByteArray& rawLine : bytes.split('\n')) {
    const QString line = QString::fromUtf8(rawLine).trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';')) ||
        line.startsWith(QLatin1Char('['))) {
      continue;
    }
    const qsizetype eq = line.indexOf(QLatin1Char('='));
    if (eq <= 0) continue;
    const QString key = line.left(eq).trimmed();
    QString value = line.mid(eq + 1).trimmed();
    if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"'))) {
      value = value.mid(1, value.size() - 2);
    }
    if (!key.isEmpty()) out.insert(key, value);
  }
  return out;
}

QString resolvePrismIcon(const QString& instancesRoot, const QString& instanceDir,
                         const QString& iconKey) {
  if (!iconKey.isEmpty() && !iconKey.contains(QLatin1Char('/')) &&
      !iconKey.contains(QStringLiteral(".."))) {
    const QDir parentDir = QFileInfo(instancesRoot).dir();
    const QString iconsDir = parentDir.filePath(QStringLiteral("icons"));
    for (const QString& ext : {QStringLiteral(".png"), QStringLiteral(".jpg"), QStringLiteral(".svg"),
                               QStringLiteral(".webp"), QString{}}) {
      const QFileInfo candidate(iconsDir + QLatin1Char('/') + iconKey + ext);
      if (candidate.isFile() && !candidate.isSymLink()) return candidate.canonicalFilePath();
    }
  }
  const QFileInfo localIcon(instanceDir + QStringLiteral("/.minecraft/icon.png"));
  if (localIcon.isFile() && !localIcon.isSymLink()) return localIcon.canonicalFilePath();
  return {};
}
} // namespace

MinecraftScanner::Options MinecraftScanner::defaultOptions() {
  const QString home = QDir::homePath();
  const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
  const QString shareDir = dataHome.isEmpty() ? home + QStringLiteral("/.local/share") : dataHome;
  return {
      .prismInstanceRoots =
          {shareDir + QStringLiteral("/PrismLauncher/instances"),
           home + QStringLiteral(
                      "/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher/instances")},
      .officialRoot = home + QStringLiteral("/.minecraft"),
      .prismExecutable = QStandardPaths::findExecutable(QStringLiteral("prismlauncher")),
      .flatpakExecutable = QStandardPaths::findExecutable(QStringLiteral("flatpak")),
      .officialExecutable = QStandardPaths::findExecutable(QStringLiteral("minecraft-launcher")),
  };
}

LauncherScanResult MinecraftScanner::scan(const Options& options) {
  LauncherScanResult result;
  QSet<QString> seenIds;

  // 1. Prism Launcher instances (native and Flatpak).
  for (const QString& rawRoot : options.prismInstanceRoots) {
    if (rawRoot.isEmpty()) continue;
    const QFileInfo rootInfo(rawRoot);
    if (!rootInfo.exists()) continue;
    if (!rootInfo.isDir() || !rootInfo.isReadable()) {
      result.incomplete = true;
      result.warnings.append(
          QStringLiteral("Prism Launcher folder could not be read: %1").arg(rawRoot));
      continue;
    }
    const QString cleanConfigured = QDir::cleanPath(rawRoot);
    const QString cleanRoot = QDir::cleanPath(rootInfo.canonicalFilePath());
    const bool isFlatpak =
        cleanConfigured.contains(QStringLiteral("/.var/app/org.prismlauncher.PrismLauncher/")) ||
        cleanRoot.contains(QStringLiteral("/.var/app/org.prismlauncher.PrismLauncher/"));
    const QString exe = isFlatpak ? options.flatpakExecutable : options.prismExecutable;
    result.roots.append(cleanRoot);

    const QFileInfoList entries =
        QDir(cleanRoot).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    int scanned = 0;
    for (const QFileInfo& dirEntry : entries) {
      if (scanned >= kMaxInstances) {
        result.partial = true;
        result.warnings.append(QStringLiteral("Stopped reading Prism Launcher after %1 instances")
                                   .arg(kMaxInstances));
        break;
      }
      const QString dirName = dirEntry.fileName();
      if (dirName.startsWith(QLatin1Char('.'))) continue;
      const QString cfgPath = dirEntry.filePath() + QStringLiteral("/instance.cfg");
      const QFileInfo cfgInfo(cfgPath);
      if (!cfgInfo.isFile() || cfgInfo.isSymLink()) continue;
      if (cfgInfo.size() > kMaxConfigBytes) {
        result.partial = true;
        result.warnings.append(QStringLiteral("Skipped oversized Prism config: %1").arg(cfgPath));
        continue;
      }
      QFile cfgFile(cfgPath);
      if (!cfgFile.open(QIODevice::ReadOnly)) {
        result.incomplete = true;
        result.warnings.append(QStringLiteral("Could not read Prism config: %1").arg(cfgPath));
        continue;
      }
      const QHash<QString, QString> kv = parseSimpleIni(cfgFile.read(kMaxConfigBytes));
      const QString name = kv.value(QStringLiteral("name")).trimmed();
      const QString title = name.isEmpty() ? dirName : name;
      const QString id =
          QStringLiteral("prism:%1:%2").arg(isFlatpak ? QStringLiteral("flatpak") : QStringLiteral("native"), dirName);
      if (seenIds.contains(id)) continue;
      seenIds.insert(id);
      ++scanned;

      const qint64 lastLaunchMs = kv.value(QStringLiteral("lastLaunchTime")).toLongLong();
      const qint64 lastPlayed = lastLaunchMs > 100000000000LL ? (lastLaunchMs / 1000) : lastLaunchMs;
      bool okPlaytime = false;
      const qint64 totalTime = kv.value(QStringLiteral("totalTimePlayed")).toLongLong(&okPlaytime);

      QStringList args;
      if (isFlatpak) {
        args << QStringLiteral("run") << QStringLiteral("org.prismlauncher.PrismLauncher");
      }
      args << QStringLiteral("--launch") << dirName;

      LauncherGameRecord rec;
      rec.gameId = id;
      rec.title = title;
      rec.subtitle = isFlatpak ? QStringLiteral("Prism Launcher · Flatpak")
                               : QStringLiteral("Prism Launcher");
      rec.path = QDir::cleanPath(dirEntry.canonicalFilePath());
      rec.coverPath = resolvePrismIcon(cleanRoot, rec.path, kv.value(QStringLiteral("iconKey")));
      rec.executable = exe;
      rec.arguments = args;
      rec.directory = rec.path;
      rec.playtimeSeconds = okPlaytime && totalTime >= 0 ? totalTime : 0;
      rec.lastPlayed = lastPlayed > 0 ? lastPlayed : 0;
      rec.flatpak = isFlatpak;
      result.games.append(std::move(rec));
    }
  }

  // 2. Official Minecraft Launcher (~/.minecraft/launcher_profiles.json).
  if (!options.officialRoot.isEmpty()) {
    const QFileInfo mcInfo(options.officialRoot);
    const QString profilesPath = options.officialRoot + QStringLiteral("/launcher_profiles.json");
    const QFileInfo profInfo(profilesPath);
    if (mcInfo.isDir() && profInfo.isFile() && !profInfo.isSymLink()) {
      const QString cleanRoot = QDir::cleanPath(mcInfo.canonicalFilePath());
      result.roots.append(cleanRoot);
      if (profInfo.size() > kMaxProfilesBytes) {
        result.warnings.append(
            QStringLiteral("Skipped oversized Minecraft profiles file: %1").arg(profilesPath));
      } else {
        QFile f(profilesPath);
        if (!f.open(QIODevice::ReadOnly)) {
          result.incomplete = true;
          result.warnings.append(
              QStringLiteral("Could not read Minecraft profiles: %1").arg(profilesPath));
        } else {
          QJsonParseError err;
          const QJsonDocument doc = QJsonDocument::fromJson(f.read(kMaxProfilesBytes), &err);
          if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            result.warnings.append(
                QStringLiteral("Malformed Minecraft profiles JSON: %1").arg(profilesPath));
          } else {
            const QJsonObject profiles = doc.object().value(QStringLiteral("profiles")).toObject();
            if (!profiles.isEmpty() && !options.officialExecutable.isEmpty()) {
              qint64 newestLastPlayed = 0;
              for (auto it = profiles.constBegin(); it != profiles.constEnd(); ++it) {
                const QString lastUsed =
                    it.value().toObject().value(QStringLiteral("lastUsed")).toString();
                const QDateTime dt = QDateTime::fromString(lastUsed, Qt::ISODateWithMs);
                if (dt.isValid()) {
                  newestLastPlayed = std::max(newestLastPlayed, dt.toSecsSinceEpoch());
                }
              }
              const QString id = QStringLiteral("minecraft:official");
              if (!seenIds.contains(id)) {
                seenIds.insert(id);
                LauncherGameRecord rec;
                rec.gameId = id;
                rec.title = QStringLiteral("Minecraft");
                rec.subtitle = QStringLiteral("Minecraft Launcher");
                rec.path = cleanRoot;
                rec.executable = options.officialExecutable;
                rec.directory = cleanRoot;
                rec.lastPlayed = newestLastPlayed;
                result.games.append(std::move(rec));
              }
            }
          }
        }
      }
    }
  }

  result.roots.removeDuplicates();
  return result;
}
