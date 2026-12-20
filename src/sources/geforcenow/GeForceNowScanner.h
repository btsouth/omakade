#pragma once

#include "sources/LauncherGame.h"

#include <QString>
#include <QStringList>

// Discovers the official NVIDIA GeForce NOW Linux Flatpak (com.nvidia.geforcenow),
// installed by Omarchy's Gaming menu.
class GeForceNowScanner final {
public:
  struct Options {
    QStringList flatpakExportDirs; // ~/.local/share/flatpak/exports, /var/lib/flatpak/exports
    QString flatpakExecutable;     // flatpak binary
  };

  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static LauncherScanResult scan(const Options& options = defaultOptions());
};
