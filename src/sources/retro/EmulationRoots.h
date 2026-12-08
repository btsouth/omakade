#pragma once

#include <QString>
#include <QStringList>

// Folders that hold one subfolder per console: EmuDeck's ~/Emulation trees and the
// ~/Games/roms folder Omarchy's RetroArch installer creates.
class EmulationRoots final {
public:
  // In search order. Home comes from QDir::homePath(), so tests can set HOME.
  [[nodiscard]] static QStringList all();
  // Omarchy's ROM folder. Loose files directly inside it are scanned too.
  [[nodiscard]] static QString omarchyRoms();
};
