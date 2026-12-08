#pragma once

#include "sources/LauncherGame.h"

#include <QString>

// Game Vibes is Omarchy's set of single-page HTML games, opened in one browser window by
// omarchy-games-vibes-launch. Omarchy ships some under its own folder and the user makes
// more in ~/Games/vibes, where a folder of the same name replaces the shipped game. Each
// game is a folder named like a command holding an index.html, with an optional icon.svg.
class GameVibesScanner final {
public:
  struct Options {
    // omarchy-games-vibes-launch. Without it Game Vibes is not installed.
    QString launcher;
    // $OMARCHY_PATH/default/games/vibes.
    QString shippedDirectory;
    // ~/Games/vibes.
    QString userDirectory;
    // Where the launcher runs from; it needs no folder of its own.
    QString workingDirectory;
  };
  [[nodiscard]] static Options defaultOptions();
  [[nodiscard]] static LauncherScanResult scan(const Options& options);
  // The Omarchy folder Game Vibes ships in: $OMARCHY_PATH, else /usr/share/omarchy. The
  // launcher needs it as OMARCHY_PATH, which only Hyprland's environment sets.
  [[nodiscard]] static QString omarchyRoot();
  // A game folder name the launcher accepts.
  [[nodiscard]] static bool validName(const QString& name);
  // The title and description of a game page, read from its first bytes.
  struct PageInfo {
    QString title;
    QString description;
  };
  [[nodiscard]] static PageInfo pageInfo(const QByteArray& head);
  // How much of index.html is read for its title, and how much is searched for a
  // controller read.
  static constexpr qint64 kMetadataBytes = 8 * 1024;
  static constexpr qint64 kControllerBytes = 512 * 1024;
};
