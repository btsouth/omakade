#pragma once

#include "sources/LauncherGame.h"

#include <QString>
#include <QStringList>

// Discovers Omarchy's Xbox Cloud Gaming web app (`Xbox Cloud Gaming.desktop`).
// Validated strictly to the exact https://www.xbox.com/ origin and tracked as a
// compositor WindowSession (never signalling browser PIDs).
class XboxCloudScanner final {
public:
  struct Options {
    QStringList applicationDirectories;
    QString webappLauncher; // omarchy-launch-webapp
  };

  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static bool isAllowedUrl(const QString& url);
  [[nodiscard]] static LauncherScanResult scan(const Options& options = defaultOptions());
};
