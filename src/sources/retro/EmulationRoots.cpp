#include "sources/retro/EmulationRoots.h"

#include <QDir>

QStringList EmulationRoots::all() {
  const QString home = QDir::homePath();
  return {home + QStringLiteral("/Emulation/roms"), home + QStringLiteral("/Emulation/Games"),
          omarchyRoms(), QStringLiteral("/data/Emulation/roms"),
          QStringLiteral("/data/Emulation/Games")};
}

QString EmulationRoots::omarchyRoms() {
  return QDir::homePath() + QStringLiteral("/Games/roms");
}
