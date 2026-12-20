#pragma once

#include "sources/LauncherGame.h"

#include <QString>
#include <QStringList>

// Discovers programs configured inside Bottles (native & Flatpak) by reading each
// bottle's `bottle.yml` with a strictly bounded, anchor-free YAML subset parser.
// Deduplicates Battle.net entries owned by BattleNetScanner.
class BottlesScanner final {
public:
  struct Options {
    QStringList bottleRoots;     // Native & Flatpak .../bottles/bottles directories
    QString bottlesCli;          // bottles-cli binary (native)
    QString flatpakExecutable;   // flatpak binary
  };

  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static LauncherScanResult scan(const Options& options = defaultOptions());
};
