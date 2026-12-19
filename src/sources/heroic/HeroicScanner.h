#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

struct GogLaunchTask {
  QString executablePath;
  QStringList arguments;
  QString workingDirectory;
  bool windows = false;
};

struct HeroicGameRecord {
  QString key;
  QString appId;
  QString runner;
  QString title;
  QString installPath;
  QString winePrefix;
  QString coverPath;
  QString heroPath;
  int playtimeMinutes = 0;
  qint64 lastPlayed = 0;
  bool flatpak = false;
  bool installed = true;
  QStringList libraryRoots;
};

struct HeroicScanResult {
  QVector<HeroicGameRecord> games;
  QStringList roots;
  QStringList gogRoots;
  QStringList unavailableGogRoots;
  QStringList removedGogRoots;
  QStringList warnings;
  QHash<QString, QStringList> missingLibraries;
  bool incomplete = false;
  bool gogIncomplete = false;
  bool managedGogIncomplete = false;
};

class HeroicScanner final {
public:
  [[nodiscard]] static QStringList discoverRoots(const QStringList& extraGogRoots = {});
  [[nodiscard]] static HeroicScanResult scan(const QStringList& roots);
  [[nodiscard]] static std::optional<GogLaunchTask> gogLaunchTask(const QString& installPath,
                                                                  const QString& appId);
};
