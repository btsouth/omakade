#include "sources/retroarch/RetroArchScanner.h"

#include "sources/ScannerUtils.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <limits>

namespace {
constexpr qint64 kMaximumJsonBytes = 16LL * 1024 * 1024;
constexpr qint64 kMaximumRuntimeBytes = 1LL * 1024 * 1024;
constexpr int kMaximumGames = 100000;

struct Paths {
  QString playlists;
  QString thumbnails;
  QString runtimeLogs;
  QStringList coreInfoDirectories;
};

const QString kFlatpakMarker = QStringLiteral("/.var/app/org.libretro.RetroArch/");

// The RetroArch Flatpak writes its own sandbox paths (/var/config, /var/data) into
// retroarch.cfg. Map them back to the host so playlists, thumbnails, and logs resolve.
QString hostPath(QString path, const QString& root) {
  const qsizetype marker = root.indexOf(kFlatpakMarker);
  if (marker < 0 || path.isEmpty()) {
    return path;
  }
  const QString appDirectory = root.left(marker + kFlatpakMarker.size() - 1);
  if (path.startsWith(QStringLiteral("/var/config/"))) {
    path.replace(0, 11, appDirectory + QStringLiteral("/config"));
  } else if (path.startsWith(QStringLiteral("/var/data/"))) {
    path.replace(0, 9, appDirectory + QStringLiteral("/data"));
  }
  return path;
}

QString configValue(const QString& contents, const QString& key) {
  const QRegularExpression expression(
      QStringLiteral("(?m)^\\s*%1\\s*=\\s*\"([^\"\\r\\n]*)\"\\s*(?:#.*)?$")
          .arg(QRegularExpression::escape(key)));
  return ScannerUtils::expandHomePath(expression.match(contents).captured(1).left(4096), true);
}

Paths pathsFor(const QString& root) {
  Paths paths{.playlists = root + QStringLiteral("/playlists"),
              .thumbnails = root + QStringLiteral("/thumbnails"),
              .runtimeLogs = {},
              .coreInfoDirectories = {}};
  QFile config(root + QStringLiteral("/retroarch.cfg"));
  if (config.open(QIODevice::ReadOnly | QIODevice::Text) && config.size() <= kMaximumJsonBytes) {
    const QString contents = QString::fromUtf8(config.readAll());
    const QString playlists =
        hostPath(configValue(contents, QStringLiteral("playlist_directory")), root);
    const QString thumbnails =
        hostPath(configValue(contents, QStringLiteral("thumbnails_directory")), root);
    paths.runtimeLogs =
        hostPath(configValue(contents, QStringLiteral("runtime_log_directory")), root);
    const QString info =
        hostPath(configValue(contents, QStringLiteral("libretro_info_path")), root);
    if (!playlists.isEmpty()) {
      paths.playlists = playlists;
    }
    if (!thumbnails.isEmpty()) {
      paths.thumbnails = thumbnails;
    }
    if (!info.isEmpty()) {
      paths.coreInfoDirectories.append(info);
    }
  }
  if (paths.runtimeLogs.isEmpty()) {
    paths.runtimeLogs = paths.playlists + QStringLiteral("/logs");
  }
  paths.coreInfoDirectories.append(root + QStringLiteral("/cores"));
  paths.coreInfoDirectories.append(QStringLiteral("/usr/share/libretro/info"));
  return paths;
}

// RetroArch names runtime log folders after the short core name from the core's .info file,
// while playlists store the long display name. Resolve every candidate we can.
QStringList coreNameCandidates(const Paths& paths, const QString& corePath, const QString& coreName,
                               QHash<QString, QString>* infoCache) {
  QStringList candidates;
  const auto add = [&candidates](const QString& value) {
    const QString trimmed = value.trimmed();
    if (!trimmed.isEmpty() && !candidates.contains(trimmed)) {
      candidates.append(trimmed);
    }
  };
  const QString coreBase = QFileInfo(corePath).completeBaseName();
  if (!coreBase.isEmpty()) {
    if (!infoCache->contains(coreBase)) {
      QString resolved;
      static const QRegularExpression coreNameLine(
          QStringLiteral("(?m)^\\s*corename\\s*=\\s*\"([^\"\\r\\n]+)\""));
      for (const QString& directory : paths.coreInfoDirectories) {
        QFile info(directory + QLatin1Char('/') + coreBase + QStringLiteral(".info"));
        if (!info.open(QIODevice::ReadOnly | QIODevice::Text) ||
            info.size() > kMaximumRuntimeBytes) {
          continue;
        }
        resolved = coreNameLine.match(QString::fromUtf8(info.readAll())).captured(1);
        if (!resolved.isEmpty()) {
          break;
        }
      }
      infoCache->insert(coreBase, resolved);
    }
    add(infoCache->value(coreBase));
  }
  static const QRegularExpression parenthesized(QStringLiteral("\\(([^()]+)\\)\\s*$"));
  add(parenthesized.match(coreName).captured(1));
  add(coreName);
  return candidates;
}

QString sanitizedThumbnailName(QString name) {
  static const QRegularExpression invalid(QStringLiteral("[&*/:`<>?\\\\|]"));
  return name.replace(invalid, QStringLiteral("_")).trimmed();
}

QString shortenedLabel(QString label) {
  static const QRegularExpression suffix(QStringLiteral("\\s*(?:\\([^)]*\\)|\\[[^]]*\\])\\s*$"));
  static const QRegularExpression spaces(QStringLiteral("\\s+"));
  while (suffix.match(label).hasMatch()) {
    label.remove(suffix).replace(spaces, QStringLiteral(" "));
  }
  return label.trimmed();
}

using DirectoryListings = QHash<QString, QSet<QString>>;

const QSet<QString>& filenamesIn(DirectoryListings& listings, const QString& directory) {
  auto found = listings.find(directory);
  if (found == listings.end()) {
    const auto names = QDir(directory).entryList(QDir::Files | QDir::Hidden, QDir::Unsorted);
    found = listings.insert(directory, QSet<QString>(names.cbegin(), names.cend()));
  }
  return found.value();
}

QString artworkPath(const QString& directory, const QStringList& names,
                    DirectoryListings& listings) {
  const auto& files = filenamesIn(listings, directory);
  for (const QString& name : names) {
    for (const QString& extension : {QStringLiteral(".png"), QStringLiteral(".jpg"),
                                     QStringLiteral(".jpeg"), QStringLiteral(".webp")}) {
      const QString filename = name + extension;
      if (files.contains(filename)) {
        return directory + QLatin1Char('/') + filename;
      }
    }
  }
  return {};
}

QString runtimeFileName(const QString& contentPath) {
  // Archived content is stored as archive.zip#inner.rom and RetroArch logs the inner name.
  const qsizetype archive = contentPath.lastIndexOf(QLatin1Char('#'));
  const QString fileName =
      QFileInfo(archive >= 0 ? contentPath.mid(archive + 1) : contentPath).fileName();
  const qsizetype dot = fileName.lastIndexOf(QLatin1Char('.'));
  return (dot > 0 ? fileName.left(dot) : fileName) + QStringLiteral(".lrtl");
}

void readRuntime(const Paths& paths, const QString& contentPath, const QStringList& coreNames,
                 DirectoryListings& listings, qint64* seconds, qint64* lastPlayed) {
  const QString fileName = runtimeFileName(contentPath);
  QStringList directories;
  for (const QString& coreName : coreNames) {
    directories.append(paths.runtimeLogs + QLatin1Char('/') + coreName);
  }
  directories.append(paths.runtimeLogs);
  for (const QString& directory : directories) {
    if (!filenamesIn(listings, directory).contains(fileName))
      continue;
    QFile file(directory + QLatin1Char('/') + fileName);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaximumRuntimeBytes) {
      continue;
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
      continue;
    }
    const QJsonObject runtime = document.object();
    const QStringList parts = runtime.value(QStringLiteral("runtime")).toString().split(':');
    if (parts.size() == 3) {
      bool hoursOkay = false;
      bool minutesOkay = false;
      bool secondsOkay = false;
      const qint64 hours = parts.at(0).toLongLong(&hoursOkay);
      const qint64 minutes = parts.at(1).toLongLong(&minutesOkay);
      const qint64 remainder = parts.at(2).toLongLong(&secondsOkay);
      if (hoursOkay && minutesOkay && secondsOkay && hours >= 0 &&
          hours <= (std::numeric_limits<qint64>::max() - 3599) / 3600 && minutes >= 0 &&
          minutes < 60 && remainder >= 0 && remainder < 60) {
        *seconds = hours * 3600 + minutes * 60 + remainder;
      }
    }
    const QDateTime date =
        QDateTime::fromString(runtime.value(QStringLiteral("last_played")).toString(),
                              QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (date.isValid()) {
      *lastPlayed = date.toSecsSinceEpoch();
    }
    return;
  }
}

bool ignoredPlaylist(const QString& name) {
  static const QSet<QString> ignored = {
      QStringLiteral("content_history"), QStringLiteral("content_favorites"),
      QStringLiteral("content_music_history"), QStringLiteral("content_video_history"),
      QStringLiteral("content_image_history")};
  return ignored.contains(name.toLower());
}

QString identityFor(const QString& contentPath) {
  return QString::fromLatin1(
      QCryptographicHash::hash(contentPath.toUtf8(), QCryptographicHash::Sha256).toHex());
}
} // namespace

QStringList RetroArchScanner::discoverRoots() {
  const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
  const QString home = QDir::homePath();
  QStringList candidates = {
      config + QStringLiteral("/retroarch"),
      home + QStringLiteral("/.var/app/org.libretro.RetroArch/config/retroarch")};
  candidates.removeDuplicates();
  QStringList roots;
  for (const QString& root : candidates) {
    const Paths paths = pathsFor(root);
    if (QFileInfo(root + QStringLiteral("/retroarch.cfg")).isFile() ||
        QDir(paths.playlists).exists()) {
      roots.append(root);
    }
  }
  return roots;
}

RetroArchScanResult RetroArchScanner::scan(const QStringList& roots) {
  RetroArchScanResult result;
  QSet<QString> contentPaths;
  QHash<QString, QString> infoCache;
  DirectoryListings listings;
  for (const QString& root : roots) {
    const Paths paths = pathsFor(root);
    QDir playlistDirectory(paths.playlists);
    if (!playlistDirectory.exists()) {
      continue;
    }
    result.roots.append(root);
    const bool flatpak = root.contains(kFlatpakMarker);
    const QFileInfoList playlists = playlistDirectory.entryInfoList(
        {QStringLiteral("*.lpl")}, QDir::Files | QDir::Readable, QDir::Name);
    for (const QFileInfo& playlistInfo : playlists) {
      const QString playlistName = playlistInfo.completeBaseName();
      if (ignoredPlaylist(playlistName)) {
        continue;
      }
      QFile file(playlistInfo.absoluteFilePath());
      if (!file.open(QIODevice::ReadOnly) || file.size() > kMaximumJsonBytes) {
        result.incomplete = true;
        result.warnings.append(
            QStringLiteral("Could not read %1").arg(playlistInfo.absoluteFilePath()));
        continue;
      }
      QJsonParseError error;
      const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
      if (error.error != QJsonParseError::NoError || !document.isObject()) {
        result.incomplete = true;
        result.warnings.append(QStringLiteral("Could not parse %1: %2")
                                   .arg(playlistInfo.absoluteFilePath(), error.errorString()));
        continue;
      }
      const QJsonObject playlist = document.object();
      const QString defaultCorePath =
          playlist.value(QStringLiteral("default_core_path")).toString().left(4096);
      const QString defaultCoreName =
          playlist.value(QStringLiteral("default_core_name")).toString().left(512);
      for (const QJsonValue value : playlist.value(QStringLiteral("items")).toArray()) {
        if (result.games.size() >= kMaximumGames) {
          result.incomplete = true;
          result.warnings.append(
              QStringLiteral("RetroArch library exceeds %1 games").arg(kMaximumGames));
          return result;
        }
        const QJsonObject item = value.toObject();
        const QString contentPath =
            hostPath(ScannerUtils::expandHomePath(
                         item.value(QStringLiteral("path")).toString().left(4096), true),
                     root);
        const QString title = item.value(QStringLiteral("label")).toString().trimmed().left(512);
        if (contentPath.isEmpty() || title.isEmpty() || contentPaths.contains(contentPath)) {
          continue;
        }
        QString corePath = item.value(QStringLiteral("core_path")).toString().trimmed().left(4096);
        QString coreName = item.value(QStringLiteral("core_name")).toString().trimmed().left(512);
        if (corePath.isEmpty() || corePath == QStringLiteral("DETECT")) {
          corePath = defaultCorePath;
          if (coreName.isEmpty() || coreName == QStringLiteral("DETECT")) {
            coreName = defaultCoreName;
          }
        }
        if (corePath == QStringLiteral("DETECT")) {
          corePath.clear();
        }
        if (coreName == QStringLiteral("DETECT")) {
          coreName.clear();
        }
        QString database = item.value(QStringLiteral("db_name")).toString().trimmed().left(512);
        if (database.endsWith(QStringLiteral(".lpl"), Qt::CaseInsensitive)) {
          database.chop(4);
        }
        const QString artworkPlaylist = database.isEmpty() ? playlistName : database;
        const QFileInfo contentInfo(contentPath);
        QStringList artworkNames;
        for (const QString& rawName : {contentInfo.completeBaseName(), title, shortenedLabel(title)}) {
          const QString name = sanitizedThumbnailName(rawName);
          if (!name.isEmpty() && !artworkNames.contains(name))
            artworkNames.append(name);
        }
        const QString artworkRoot = paths.thumbnails + QLatin1Char('/') + artworkPlaylist;
        qint64 playtimeSeconds = 0;
        qint64 lastPlayed = 0;
        readRuntime(paths, contentPath, coreNameCandidates(paths, corePath, coreName, &infoCache),
                    listings, &playtimeSeconds, &lastPlayed);
        result.games.append(
            {.gameId = identityFor(contentPath),
             .title = title,
             .contentPath = contentPath,
             .corePath = ScannerUtils::expandHomePath(corePath, true),
             .coreName = coreName,
             .coverPath = artworkPath(artworkRoot + QStringLiteral("/Named_Boxarts"),
                                      artworkNames, listings),
             .heroPath = artworkPath(artworkRoot + QStringLiteral("/Named_Snaps"),
                                     artworkNames, listings),
             .system = database.isEmpty() ? playlistName : database,
             .playtimeSeconds = playtimeSeconds,
             .lastPlayed = lastPlayed,
             .flatpak = flatpak});
        contentPaths.insert(contentPath);
      }
    }
  }
  return result;
}
