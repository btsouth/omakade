#pragma once

#include "sources/LauncherGame.h"

#include <QString>
#include <QStringList>

// Discovers installed Itch.io games via read-only bounded SQLite queries against
// butler.db (native and Flatpak).
class ItchScanner final {
public:
  struct Options {
    QStringList databasePaths;   // ~/.config/itch/db/butler.db and Flatpak equivalent
    QString itchExecutable;      // itch binary (if installed)
    QString flatpakExecutable;   // flatpak binary
    QString xdgOpenExecutable;   // fallback for itch:// URLs
  };

  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static LauncherScanResult scan(const Options& options = defaultOptions());
};
