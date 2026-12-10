#include "sources/retro/RomFolderScanner.h"

#include "sources/retro/EmulationRoots.h"

#include "library/ConsoleCatalog.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace {
QString identityFor(const QString& contentPath) {
  return QString::fromLatin1(
      QCryptographicHash::hash(contentPath.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString displayTitle(const QString& fileName) {
  static const QRegularExpression parenthesized(QStringLiteral("\\([^)]*\\)"));
  static const QRegularExpression bracketed(QStringLiteral("\\[[^\\]]*\\]"));
  QString title = QFileInfo(fileName).completeBaseName();
  title.remove(parenthesized);
  title.remove(bracketed);
  return title.simplified();
}

bool hasExtension(const QString& fileName, const QStringList& extensions) {
  const QString suffix = QFileInfo(fileName).suffix();
  for (const QString& extension : extensions) {
    if (suffix.compare(extension, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }
  return false;
}

// The console a loose file belongs to, when its extension names exactly one.
// Disc images, cue sheets, playlists and archives are used by many consoles,
// including some the catalog does not list, so they never name one.
const ConsoleDefinition* consoleForLooseFile(const QString& fileName) {
  static const QStringList shared = {
      QStringLiteral("iso"), QStringLiteral("bin"), QStringLiteral("cue"), QStringLiteral("chd"),
      QStringLiteral("img"), QStringLiteral("ccd"), QStringLiteral("m3u"), QStringLiteral("zip"),
      QStringLiteral("7z"),
      // Mega Drive dumps can end in .md, but loose in this folder it is far more often a README.
      QStringLiteral("md")};
  if (hasExtension(fileName, shared)) {
    return nullptr;
  }
  const ConsoleDefinition* match = nullptr;
  for (const ConsoleDefinition& console : ConsoleCatalog::all()) {
    if (!hasExtension(fileName, console.extensions)) {
      continue;
    }
    if (match != nullptr) {
      return nullptr;
    }
    match = &console;
  }
  return match != nullptr && !match->dedicatedSource ? match : nullptr;
}

using SidecarListings = QHash<QString, QSet<QString>>;

QString sidecarCover(const QFileInfo& rom, SidecarListings& listings) {
  static const QStringList extensions{QStringLiteral(".png"), QStringLiteral(".jpg"),
                                      QStringLiteral(".jpeg")};
  static const QStringList filters{QStringLiteral("*.png"), QStringLiteral("*.jpg"),
                                   QStringLiteral("*.jpeg")};
  const QString directory = rom.absolutePath();
  auto found = listings.find(directory);
  if (found == listings.end()) {
    QSet<QString> names;
    // The old exists() checks accepted directories and other existing filesystem
    // entries too, but excluded dangling symlinks.
    const QDir::Filters entries =
        QDir::Files | QDir::Dirs | QDir::System | QDir::Hidden | QDir::CaseSensitive;
    for (const QFileInfo& image : QDir(directory).entryInfoList(filters, entries, QDir::Unsorted)) {
      if (image.exists())
        names.insert(image.fileName());
    }
    found = listings.insert(directory, names);
  }
  const QString stem = rom.completeBaseName();
  for (const QString& extension : extensions) {
    const QString filename = stem + extension;
    if (found.value().contains(filename))
      return directory + QLatin1Char('/') + filename;
  }
  return {};
}

RetroArchGameRecord recordFor(const QString& filePath, const ConsoleDefinition& console,
                              SidecarListings& listings) {
  const QFileInfo file(filePath);
  QString title = displayTitle(file.fileName());
  if (title.isEmpty()) {
    title = file.completeBaseName();
  }
  return RetroArchGameRecord{.gameId = identityFor(filePath),
                             .title = title,
                             .contentPath = filePath,
                             .corePath = {},
                             .coreName = {},
                             .coverPath = sidecarCover(file, listings),
                             .heroPath = {},
                             .system = console.libretroPlaylist,
                             .playtimeSeconds = 0,
                             .lastPlayed = 0,
                             .flatpak = false};
}
} // namespace

QString RomFolderScanner::canonicalPath(const QString& path) {
  const QString cleaned = QDir::cleanPath(path);
  const QString canonical = QFileInfo(cleaned).canonicalFilePath();
  return canonical.isEmpty() ? cleaned : canonical;
}

QString RomFolderScanner::encode(const QString& path, const QString& system) {
  return QDir::cleanPath(path) + QLatin1Char('|') + system;
}

QVector<RomFolder> RomFolderScanner::parseEncoded(const QStringList& encoded) {
  QVector<RomFolder> folders;
  QSet<QString> seen;
  for (const QString& entry : encoded) {
    const QString trimmed = entry.trimmed();
    if (trimmed.isEmpty()) {
      continue;
    }
    const qsizetype split = trimmed.lastIndexOf(QLatin1Char('|'));
    QString path = split >= 0 ? trimmed.left(split) : trimmed;
    QString system = split >= 0 ? trimmed.mid(split + 1) : QString{};
    path = QDir::cleanPath(path);
    if (path.startsWith(QStringLiteral("~/"))) {
      path.replace(0, 1, QDir::homePath());
    }
    if (system.isEmpty()) {
      system = ConsoleCatalog::idFor(QFileInfo(path).fileName());
    } else {
      system = ConsoleCatalog::idFor(system);
    }
    const QString key = canonicalPath(path) + QLatin1Char('|') + system;
    if (path.isEmpty() || system.isEmpty() || seen.contains(key)) {
      continue;
    }
    seen.insert(key);
    folders.append({.path = path, .system = system});
  }
  return folders;
}

QVector<RomFolder> RomFolderScanner::discoverAutoFolders() {
  QStringList encoded;
  for (const QString& root : EmulationRoots::all()) {
    const QDir directory(root);
    if (!directory.exists()) {
      continue;
    }
    const QFileInfoList entries = directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
      const ConsoleDefinition* console = ConsoleCatalog::find(entry.fileName());
      if (console == nullptr || console->dedicatedSource) {
        continue;
      }
      bool folderMatch = entry.fileName().compare(console->id, Qt::CaseInsensitive) == 0;
      for (const QString& folderName : console->folderNames) {
        folderMatch = folderMatch ||
                      entry.fileName().compare(folderName, Qt::CaseInsensitive) == 0;
      }
      if (!folderMatch) {
        continue;
      }
      encoded.append(encode(entry.absoluteFilePath(), console->id));
    }
  }
  // Omarchy tells people to put ROMs straight into ~/Games/roms as well as into
  // console folders, so its loose files are scanned by extension.
  QVector<RomFolder> folders = parseEncoded(encoded);
  const QString omarchyRoms = EmulationRoots::omarchyRoms();
  if (QFileInfo(omarchyRoms).isDir()) {
    folders.append({.path = omarchyRoms, .system = {}, .loose = true});
  }
  return folders;
}

RetroArchScanResult RomFolderScanner::scan(const QVector<RomFolder>& folders) {
  RetroArchScanResult result;
  QSet<QString> seenPaths;
  SidecarListings listings;
  for (const RomFolder& folder : folders) {
    const QFileInfo info(folder.path);
    if (!info.isDir() || !info.isReadable()) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("ROM folder is unavailable: %1").arg(folder.path));
      continue;
    }
    result.roots.append(folder.path);
    const QString canonicalRoot = info.canonicalFilePath();
    const QString scanRoot = canonicalRoot.isEmpty() ? info.absoluteFilePath() : canonicalRoot;
    if (folder.loose) {
      const QFileInfoList files = QDir(scanRoot).entryInfoList(QDir::Files, QDir::Name);
      for (const QFileInfo& file : files) {
        const QString filePath = file.isSymLink() || canonicalRoot.isEmpty()
                                     ? canonicalPath(file.absoluteFilePath())
                                     : file.absoluteFilePath();
        const ConsoleDefinition* console = consoleForLooseFile(filePath);
        if (console == nullptr || seenPaths.contains(filePath)) {
          continue;
        }
        result.games.append(recordFor(filePath, *console, listings));
        seenPaths.insert(filePath);
      }
      continue;
    }
    const ConsoleDefinition* console = ConsoleCatalog::find(folder.system);
    if (console == nullptr || console->dedicatedSource || console->extensions.isEmpty()) {
      continue;
    }
    QDirIterator iterator(scanRoot, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
      const QString path = iterator.next();
      const QString filePath = iterator.fileInfo().isSymLink() || canonicalRoot.isEmpty()
                                   ? canonicalPath(path)
                                   : path;
      if (seenPaths.contains(filePath) || !hasExtension(filePath, console->extensions)) {
        continue;
      }
      result.games.append(recordFor(filePath, *console, listings));
      seenPaths.insert(filePath);
    }
  }
  return result;
}
