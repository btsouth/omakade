#include "sources/xboxcloud/XboxCloudScanner.h"

#include "sources/desktop/DesktopEntry.h"
#include "sources/vibes/GameVibesScanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

namespace {
constexpr qint64 kMaxDesktopBytes = 64 * 1024;

QString iconPath(const QString& icon) {
  const QFileInfo info(icon);
  return info.isAbsolute() && info.isFile() ? info.canonicalFilePath() : QString{};
}

// Reads Exec= and Icon= directly as a fallback when DesktopEntry::read rejects an Exec
// whose binary (such as omarchy-launch-webapp) lives outside the process's PATH.
bool parseDesktopFallback(const QString& path, QString* execProgram, QStringList* execArgs,
                          QString* iconOut) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return false;
  bool inDesktop = false;
  bool isApplication = false;
  for (const QByteArray& rawLine : f.read(kMaxDesktopBytes).split('\n')) {
    const QString line = QString::fromUtf8(rawLine).trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
    if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
      inDesktop = (line == QLatin1String("[Desktop Entry]"));
      continue;
    }
    if (!inDesktop) continue;
    if ((line.startsWith(QStringLiteral("NoDisplay=")) &&
         line.mid(10).trimmed().compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0) ||
        (line.startsWith(QStringLiteral("Hidden=")) &&
         line.mid(7).trimmed().compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0)) {
      return false;
    }
    if (line.startsWith(QStringLiteral("Type="))) {
      isApplication =
          line.mid(5).trimmed().compare(QStringLiteral("Application"), Qt::CaseInsensitive) == 0;
    } else if (line.startsWith(QStringLiteral("Icon="))) {
      *iconOut = line.mid(5).trimmed();
    } else if (line.startsWith(QStringLiteral("Exec="))) {
      const QStringList parts = QProcess::splitCommand(line.mid(5).trimmed());
      if (!parts.isEmpty()) {
        *execProgram = parts.first();
        *execArgs = parts.mid(1);
      }
    }
  }
  return isApplication && !execProgram->isEmpty();
}
} // namespace

XboxCloudScanner::Options XboxCloudScanner::defaultOptions() {
  QString launcher = QStandardPaths::findExecutable(QStringLiteral("omarchy-launch-webapp"));
  if (launcher.isEmpty()) {
    const QFileInfo bundled(GameVibesScanner::omarchyRoot() +
                            QStringLiteral("/bin/omarchy-launch-webapp"));
    if (bundled.isFile() && bundled.isExecutable()) launcher = bundled.absoluteFilePath();
  }
  return {
      .applicationDirectories = DesktopEntry::applicationDirectories(),
      .webappLauncher = launcher,
  };
}

bool XboxCloudScanner::isAllowedUrl(const QString& rawUrl) {
  const QUrl url(rawUrl.trimmed());
  return url.isValid() && url.scheme() == QLatin1String("https") &&
         url.host().compare(QStringLiteral("www.xbox.com"), Qt::CaseInsensitive) == 0 &&
         url.path().contains(QStringLiteral("/play"), Qt::CaseInsensitive);
}

LauncherScanResult XboxCloudScanner::scan(const Options& options) {
  LauncherScanResult result;
  for (const QString& dir : options.applicationDirectories) {
    if (dir.isEmpty()) continue;
    const QString desktopPath = dir + QStringLiteral("/Xbox Cloud Gaming.desktop");
    const QFileInfo info(desktopPath);
    if (!info.isFile()) continue;

    const std::optional<DesktopEntry> entry = DesktopEntry::read(info.absoluteFilePath());
    QString execProgram;
    QStringList execArgs;
    QString iconRaw;
    if (entry.has_value()) {
      if (entry->noDisplay) continue;
      execProgram = entry->executable;
      execArgs = entry->arguments;
      iconRaw = entry->icon;
    } else if (!parseDesktopFallback(info.absoluteFilePath(), &execProgram, &execArgs, &iconRaw)) {
      continue;
    }

    QString targetUrl;
    bool desktopUsedAppFlag = false;
    for (const QString& arg : execArgs) {
      if (isAllowedUrl(arg)) {
        targetUrl = arg.trimmed();
        break;
      }
      if (arg.startsWith(QStringLiteral("--app="))) {
        const QString candidate = arg.mid(6);
        if (isAllowedUrl(candidate)) {
          targetUrl = candidate.trimmed();
          desktopUsedAppFlag = true;
          break;
        }
      }
    }
    if (targetUrl.isEmpty()) {
      result.warnings.append(
          QStringLiteral("Skipped Xbox Cloud Gaming desktop entry with unexpected URL: %1")
              .arg(desktopPath));
      continue;
    }

    QString launcher;
    QStringList launchArgs;
    if (!options.webappLauncher.isEmpty()) {
      launcher = options.webappLauncher;
      launchArgs = {targetUrl};
    } else if (!execProgram.isEmpty() &&
               (QFileInfo(execProgram).fileName() == QLatin1String("omarchy-launch-webapp") ||
                desktopUsedAppFlag)) {
      launcher = execProgram;
      launchArgs = desktopUsedAppFlag ? QStringList{QStringLiteral("--app=") + targetUrl}
                                      : QStringList{targetUrl};
    } else {
      result.warnings.append(
          QStringLiteral("Skipped Xbox Cloud Gaming desktop entry without app-mode launcher: %1")
              .arg(desktopPath));
      continue;
    }

    result.roots.append(QDir::cleanPath(dir));
    LauncherGameRecord rec;
    rec.gameId = QStringLiteral("xbox-cloud-gaming");
    rec.title = QStringLiteral("Xbox Cloud Gaming");
    rec.subtitle = QStringLiteral("Cloud Gaming · Web App (Home button also opens Xbox guide)");
    rec.path = info.canonicalFilePath();
    rec.coverPath = iconPath(iconRaw);
    rec.executable = launcher;
    rec.arguments = launchArgs;
    rec.directory = QDir::homePath();
    rec.desktopEntry = info.canonicalFilePath();
    result.games.append(std::move(rec));
    break;
  }
  return result;
}
