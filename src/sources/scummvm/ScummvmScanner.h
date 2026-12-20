#pragma once

#include "sources/LauncherGame.h"

#include <QString>
#include <QStringList>

// Discovers configured ScummVM games from scummvm.ini (native & Flatpak).
class ScummvmScanner final {
public:
  struct Options {
    QStringList configPaths;    // ~/.config/scummvm/scummvm.ini and Flatpak equivalent
    QString scummvmExecutable;  // scummvm binary (native)
    QString flatpakExecutable;  // flatpak binary
  };

  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static LauncherScanResult scan(const Options& options = defaultOptions());
};
