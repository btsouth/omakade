#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// A game Omakade starts with a command it found rather than through an emulator's library:
// a Kyty game, through the player's own wrapper when there is one, an installed native port,
// or a Game Vibes game.
struct LauncherGameRecord {
  QString gameId;
  QString title;
  QString system;
  QString subtitle;
  QString path;
  QString serial;
  QString coverPath;
  QString heroPath;
  QString executable;
  QStringList arguments;
  QString directory;
  // Verified game executable paths discovered inside a wrapper script (such as a port's
  // `exec ./ge007`), preserved so session tracking matches the real game process.
  QStringList matchExecutables;
  // The desktop entry the command came from, when it came from one.
  QString desktopEntry;
  QString link;
  // A game that reads only the keyboard and mouse, such as a Game Vibes game that never
  // asks for a controller. Couch views say so on its card.
  bool keyboardOnly = false;
};

struct LauncherScanResult {
  QVector<LauncherGameRecord> games;
  QStringList roots;
  QStringList warnings;
  bool incomplete = false;
};
