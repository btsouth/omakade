#pragma once

#include "sources/LauncherGame.h"

#include <QString>
#include <QStringList>

// Discovers Minecraft instances from Prism Launcher (native & Flatpak) and profiles from
// the official Minecraft Launcher. All file reads are strictly bounded and read-only.
class MinecraftScanner final {
public:
  struct Options {
    QStringList prismInstanceRoots; // Native and Flatpak PrismLauncher/instances folders
    QString officialRoot;           // ~/.minecraft
    QString prismExecutable;        // prismlauncher binary (if installed natively)
    QString flatpakExecutable;      // flatpak binary (if installed)
    QString officialExecutable;     // minecraft-launcher binary (if installed)
  };

  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static LauncherScanResult scan(const Options& options = defaultOptions());
};
