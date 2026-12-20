#include "sources/geforcenow/GeForceNowScanner.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace {
constexpr char kAppId[] = "com.nvidia.geforcenow";

QString findIcon(const QString& exportDir) {
  const QStringList candidates = {
      exportDir + QStringLiteral("/share/icons/hicolor/scalable/apps/com.nvidia.geforcenow.svg"),
      exportDir + QStringLiteral("/share/icons/hicolor/256x256/apps/com.nvidia.geforcenow.png"),
      exportDir + QStringLiteral("/share/icons/hicolor/128x128/apps/com.nvidia.geforcenow.png"),
  };
  for (const QString& path : candidates) {
    const QFileInfo info(path);
    if (info.isFile()) return info.canonicalFilePath();
  }
  return {};
}
} // namespace

GeForceNowScanner::Options GeForceNowScanner::defaultOptions() {
  const QString home = QDir::homePath();
  return {
      .flatpakExportDirs = {home + QStringLiteral("/.local/share/flatpak/exports"),
                            QStringLiteral("/var/lib/flatpak/exports")},
      .flatpakExecutable = QStandardPaths::findExecutable(QStringLiteral("flatpak")),
  };
}

LauncherScanResult GeForceNowScanner::scan(const Options& options) {
  LauncherScanResult result;
  if (options.flatpakExecutable.isEmpty()) return result;

  for (const QString& exportDir : options.flatpakExportDirs) {
    if (exportDir.isEmpty()) continue;
    const QString desktop =
        exportDir + QStringLiteral("/share/applications/%1.desktop").arg(QLatin1String(kAppId));
    const QFileInfo info(desktop);
    if (!info.isFile()) continue;

    result.roots.append(QDir::cleanPath(exportDir));
    LauncherGameRecord rec;
    rec.gameId = QString::fromLatin1(kAppId);
    rec.title = QStringLiteral("NVIDIA GeForce NOW");
    rec.subtitle = QStringLiteral("Cloud Gaming · Flatpak");
    rec.path = info.canonicalFilePath();
    rec.coverPath = findIcon(exportDir);
    rec.executable = options.flatpakExecutable;
    rec.arguments = {QStringLiteral("run"), QString::fromLatin1(kAppId)};
    rec.directory = QDir::homePath();
    rec.desktopEntry = info.canonicalFilePath();
    rec.flatpak = true;
    result.games.append(std::move(rec));
    break;
  }
  return result;
}
