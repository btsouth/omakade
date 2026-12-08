#pragma once

#include "sources/retroarch/RetroArchScanner.h"

#include <QString>
#include <QStringList>
#include <QVector>

struct RomFolder {
  QString path;
  QString system;
  // Only the files directly inside, each under the one console its extension
  // belongs to. Files whose extension fits several consoles, or none, are skipped.
  bool loose = false;
};

class RomFolderScanner final {
public:
  [[nodiscard]] static QVector<RomFolder> parseEncoded(const QStringList& encoded);
  [[nodiscard]] static QVector<RomFolder> discoverAutoFolders();
  [[nodiscard]] static RetroArchScanResult scan(const QVector<RomFolder>& folders);
  [[nodiscard]] static QString encode(const QString& path, const QString& system);
  [[nodiscard]] static QString canonicalPath(const QString& path);
};
