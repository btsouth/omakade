#include "sources/steam/SteamScanner.h"

#include "sources/steam/ValveKeyValues.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace {
constexpr qint64 kMaximumAchievementCacheBytes = 16LL * 1024 * 1024;

struct Activity {
  qint64 lastPlayed = 0;
  int playtimeMinutes = 0;
};

struct AchievementCache {
  int unlocked = 0;
  int total = 0;
  QVector<SteamAchievementRecord> achievements;
};

QString cleanPath(const QString& path) {
  return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

// Steam gives every library the shape <library>/steamapps, so a game's install
// path says which library it belongs to.
QString libraryFromInstallPath(const QString& installPath) {
  const QString path = cleanPath(installPath);
  const qsizetype at = path.indexOf(QStringLiteral("/steamapps/"));
  return at > 0 ? path.left(at) : QString{};
}

bool isSteamAppId(const QString& appId) {
  // Anchored at both ends so a trailing newline or any other trailing character
  // cannot slip through into the path segment.
  static const QRegularExpression digits(QStringLiteral("\\A[0-9]+\\z"));
  return digits.match(appId.trimmed()).hasMatch();
}

struct SteamUser {
  QString root;
  QString config;
};

struct GridArtwork {
  QString cover;
  QString hero;
  QString logo;
};

struct ArtworkRole {
  QString SteamGameRecord::*field;
  QString GridArtwork::*gridField;
  QLatin1StringView gridSuffix;
  QLatin1StringView cachePrefix;
  QLatin1StringView fallbackName;
};
using namespace Qt::StringLiterals;

constexpr ArtworkRole kArtworkRoles[] = {
    {&SteamGameRecord::coverPath, &GridArtwork::cover, "p"_L1, "library_600x900."_L1,
     "library_capsule.jpg"_L1},
    {&SteamGameRecord::heroPath, &GridArtwork::hero, "_hero"_L1, "library_hero."_L1, "library_hero.jpg"_L1},
    {&SteamGameRecord::logoPath, &GridArtwork::logo, "_logo"_L1, "logo."_L1, "logo.png"_L1},
};
using GridIndex = QHash<QString, GridArtwork>;

QList<SteamUser> steamUsers(const QStringList& roots) {
  QList<SteamUser> users;
  for (const QString& root : roots) {
    const QDir userdata(root + QStringLiteral("/userdata"));
    for (const QString& user : userdata.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      users.append({root, userdata.absoluteFilePath(user + QStringLiteral("/config"))});
    }
  }
  return users;
}

QList<GridIndex> indexGrids(const QList<SteamUser>& users) {
  QList<GridIndex> grids;
  for (const SteamUser& user : users) {
    const QDir directory(user.config + QStringLiteral("/grid"));
    GridIndex grid;
    for (const QString& name : directory.entryList(QDir::Files, QDir::Name)) {
      const qsizetype dot = name.indexOf(QLatin1Char('.'));
      if (dot < 0)
        continue;
      const QStringView stem = QStringView(name).left(dot);
      for (const ArtworkRole& role : kArtworkRoles) {
        if (stem.size() <= role.gridSuffix.size() ||
            !stem.endsWith(role.gridSuffix, Qt::CaseInsensitive))
          continue;
        auto& path = grid[stem.chopped(role.gridSuffix.size()).toString()].*role.gridField;
        if (path.isEmpty())
          path = directory.absoluteFilePath(name);
        break;
      }
    }
    if (!grid.isEmpty())
      grids.append(std::move(grid));
  }
  return grids;
}

const ValveKeyValues* descend(const ValveKeyValues& root, const QStringList& path) {
  const ValveKeyValues* current = &root;
  for (const QString& part : path) {
    current = current->object(part);
    if (current == nullptr) {
      return nullptr;
    }
  }
  return current;
}

QHash<QString, Activity> readActivity(const QList<SteamUser>& users) {
  QHash<QString, Activity> result;
  for (const SteamUser& user : users) {
    ValveKeyValues values;
    if (!ValveKeyValuesParser::parseFile(
            user.config + QStringLiteral("/localconfig.vdf"),
            &values)) {
      continue;
    }
    const ValveKeyValues* apps = descend(
        values, {QStringLiteral("UserLocalConfigStore"), QStringLiteral("Software"),
                 QStringLiteral("Valve"), QStringLiteral("Steam"), QStringLiteral("apps")});
    if (apps == nullptr) {
      continue;
    }
    for (auto iterator = apps->objects.cbegin(); iterator != apps->objects.cend(); ++iterator) {
      bool numeric = false;
      iterator.key().toULongLong(&numeric);
      if (!numeric) {
        continue;
      }
      Activity& activity = result[iterator.key()];
      activity.lastPlayed = qMax(
          activity.lastPlayed, iterator.value().value(QStringLiteral("LastPlayed")).toLongLong());
      activity.playtimeMinutes = qMax(activity.playtimeMinutes,
                                      iterator.value().value(QStringLiteral("Playtime")).toInt());
    }
  }
  return result;
}

void mergeAchievementArray(const QJsonArray& source, bool hidden,
                           QVector<SteamAchievementRecord>* destination, QSet<QString>* seen) {
  for (const QJsonValue& value : source) {
    const QJsonObject object = value.toObject();
    const QString apiName = object.value(QStringLiteral("strID")).toString();
    if (apiName.isEmpty() || seen->contains(apiName)) {
      continue;
    }
    seen->insert(apiName);
    destination->append({
        .apiName = apiName,
        .title = object.value(QStringLiteral("strName")).toString(),
        .description = object.value(QStringLiteral("strDescription")).toString(),
        .iconUrl = object.value(QStringLiteral("strImage")).toString(),
        .unlocked = object.value(QStringLiteral("bAchieved")).toBool(),
        .unlockTime = object.value(QStringLiteral("rtUnlocked")).toInteger(),
        .rarity = object.value(QStringLiteral("flAchieved")).toDouble(),
        .hidden = hidden || object.value(QStringLiteral("bHidden")).toBool(),
        .currentProgress = object.value(QStringLiteral("flCurrentProgress")).toDouble(),
        .maximumProgress = object.value(QStringLiteral("flMaxProgress")).toDouble(),
    });
  }
}

AchievementCache parseAchievementFile(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > kMaximumAchievementCacheBytes) {
    return {};
  }
  const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
  if (!document.isArray()) {
    return {};
  }
  for (const QJsonValue& entryValue : document.array()) {
    const QJsonArray entry = entryValue.toArray();
    if (entry.size() != 2 || entry.at(0).toString() != QStringLiteral("achievements")) {
      continue;
    }
    const QJsonObject data = entry.at(1).toObject().value(QStringLiteral("data")).toObject();
    AchievementCache cache;
    cache.unlocked = data.value(QStringLiteral("nAchieved")).toInt();
    cache.total = data.value(QStringLiteral("nTotal")).toInt();
    QSet<QString> seen;
    mergeAchievementArray(data.value(QStringLiteral("vecHighlight")).toArray(), false,
                          &cache.achievements, &seen);
    mergeAchievementArray(data.value(QStringLiteral("vecUnachieved")).toArray(), false,
                          &cache.achievements, &seen);
    mergeAchievementArray(data.value(QStringLiteral("vecAchievedHidden")).toArray(), true,
                          &cache.achievements, &seen);
    return cache;
  }
  return {};
}

QHash<QString, AchievementCache> readAchievementCaches(const QList<SteamUser>& users) {
  QHash<QString, AchievementCache> result;
  for (const SteamUser& user : users) {
    const QString cachePath = user.config + QStringLiteral("/librarycache");
    QDir cacheDirectory(cachePath);
    for (const QString& filename :
         cacheDirectory.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
      const QString appId = QFileInfo(filename).completeBaseName();
      bool numeric = false;
      appId.toULongLong(&numeric);
      if (!numeric || filename == QStringLiteral("achievement_progress.json")) {
        continue;
      }
      const AchievementCache cache =
          parseAchievementFile(cacheDirectory.absoluteFilePath(filename));
      AchievementCache& current = result[appId];
      if (cache.achievements.size() > current.achievements.size()) {
        current.achievements = cache.achievements;
      }
      current.unlocked = qMax(current.unlocked, cache.unlocked);
      current.total = qMax(current.total, cache.total);
    }

    QFile progressFile(
        cacheDirectory.absoluteFilePath(QStringLiteral("achievement_progress.json")));
    if (!progressFile.open(QIODevice::ReadOnly) ||
        progressFile.size() > kMaximumAchievementCacheBytes) {
      continue;
    }
    const QJsonArray map = QJsonDocument::fromJson(progressFile.readAll())
                               .object()
                               .value(QStringLiteral("mapCache"))
                               .toArray();
    for (const QJsonValue& entryValue : map) {
      const QJsonArray entry = entryValue.toArray();
      if (entry.size() != 2) {
        continue;
      }
      const QString appId = QString::number(entry.at(0).toInteger());
      const QJsonObject summary = entry.at(1).toObject();
      AchievementCache& current = result[appId];
      current.unlocked =
          qMax(current.unlocked, summary.value(QStringLiteral("unlocked")).toInt());
      current.total = qMax(current.total, summary.value(QStringLiteral("total")).toInt());
    }
  }
  return result;
}

void resolveArtwork(SteamGameRecord* game, const QStringList& steamRoots,
                    const QList<GridIndex>& grids);

QString unquotePath(const QString& value) {
  const QString trimmed = value.trimmed();
  if (trimmed.size() >= 2 && trimmed.front() == QLatin1Char('"') &&
      trimmed.back() == QLatin1Char('"')) {
    return trimmed.mid(1, trimmed.size() - 2);
  }
  return trimmed;
}

void importNonSteamShortcuts(const QStringList& steamRoots, const QList<SteamUser>& users,
                             const QHash<QString, Activity>& activity,
                             const QList<GridIndex>& grids, QSet<QString>* importedIds,
                             SteamScanResult* result) {
  for (const SteamUser& user : users) {
    const QString shortcutsPath = user.config + QStringLiteral("/shortcuts.vdf");
    if (!QFileInfo::exists(shortcutsPath)) {
      continue;
    }
    ValveKeyValues parsed;
    QString error;
    if (!ValveKeyValuesParser::parseBinaryFile(shortcutsPath, &parsed, &error)) {
      result->warnings.append(
          QStringLiteral("Could not read %1: %2").arg(shortcutsPath, error));
      result->unreadableManifests.append(shortcutsPath);
      continue;
    }
    const ValveKeyValues* shortcuts = parsed.object(QStringLiteral("shortcuts"));
    if (shortcuts == nullptr) {
      continue;
    }
    for (auto iterator = shortcuts->objects.cbegin(); iterator != shortcuts->objects.cend();
         ++iterator) {
      const ValveKeyValues& entry = iterator.value();
      const QString appId = entry.value(QStringLiteral("appid"));
      const QString name = entry.value(QStringLiteral("AppName")).trimmed();
      bool numeric = false;
      appId.toULongLong(&numeric);
      if (!numeric || appId == QStringLiteral("0") || name.isEmpty() ||
          SteamScanner::isToolTitle(name) || importedIds->contains(appId)) {
        continue;
      }

      const QString exe = unquotePath(entry.value(QStringLiteral("Exe")));
      QString startDir = unquotePath(entry.value(QStringLiteral("StartDir")));
      if (startDir.isEmpty() && !exe.isEmpty()) {
        startDir = QFileInfo(exe).absolutePath();
      }
      const QString icon = unquotePath(entry.value(QStringLiteral("icon")));
      const Activity gameActivity = activity.value(appId);
      SteamGameRecord game{
          .appId = appId,
          .title = name,
          .installDirectory = startDir,
          .libraryPath = cleanPath(user.root),
          .manifestPath = shortcutsPath,
          .coverPath = {},
          .heroPath = {},
          .logoPath = {},
          .lastPlayed = qMax(gameActivity.lastPlayed, entry.value(QStringLiteral("LastPlayTime"))
                                                          .toLongLong()),
          .playtimeMinutes = gameActivity.playtimeMinutes,
          .achievementsUnlocked = 0,
          .achievementsTotal = 0,
          .achievements = {},
      };
      resolveArtwork(&game, steamRoots, grids);
      if (game.coverPath.isEmpty() && !icon.isEmpty() && QFileInfo::exists(icon)) {
        game.coverPath = icon;
      }
      result->games.append(game);
      importedIds->insert(appId);
    }
  }
}

} // namespace

QStringList SteamScanner::libraryPathsForRoot(const QString& steamRoot, QStringList* warnings,
                                              bool* incomplete) {
  QStringList paths{steamRoot};
  QString libraryFile = steamRoot + QStringLiteral("/config/libraryfolders.vdf");
  if (!QFileInfo::exists(libraryFile)) {
    libraryFile = steamRoot + QStringLiteral("/steamapps/libraryfolders.vdf");
  }

  ValveKeyValues root;
  QString error;
  if (!ValveKeyValuesParser::parseFile(libraryFile, &root, &error)) {
    if (warnings)
      warnings->append(QStringLiteral("Could not read %1: %2").arg(libraryFile, error));
    if (incomplete)
      *incomplete = true;
    return paths;
  }
  const ValveKeyValues* folders = root.object(QStringLiteral("libraryfolders"));
  if (folders == nullptr) {
    folders = &root;
  }
  for (auto iterator = folders->values.cbegin(); iterator != folders->values.cend(); ++iterator) {
    bool numeric = false;
    iterator.key().toInt(&numeric);
    if (numeric && !iterator.value().isEmpty()) {
      paths.append(cleanPath(iterator.value()));
    }
  }
  for (auto iterator = folders->objects.cbegin(); iterator != folders->objects.cend(); ++iterator) {
    bool numeric = false;
    iterator.key().toInt(&numeric);
    const QString path = iterator.value().value(QStringLiteral("path"));
    if (numeric && !path.isEmpty()) {
      paths.append(cleanPath(path));
    }
  }
  paths.removeDuplicates();
  return paths;
}

namespace {
bool hasAllArtwork(const SteamGameRecord& game) {
  return !game.coverPath.isEmpty() && !game.heroPath.isEmpty() && !game.logoPath.isEmpty();
}

void resolveArtwork(SteamGameRecord* game, const QStringList& steamRoots,
                    const QList<GridIndex>& grids) {
  for (const GridIndex& grid : grids) {
    const auto found = grid.constFind(game->appId);
    if (found == grid.cend())
      continue;
    for (const ArtworkRole& role : kArtworkRoles) {
      if ((game->*role.field).isEmpty())
        game->*role.field = found.value().*role.gridField;
    }
    if (hasAllArtwork(*game))
      return;
  }
  for (const QString& root : steamRoots) {
    const QDir cache(root + QStringLiteral("/appcache/librarycache/") + game->appId);
    QString header;
    for (const QString& name : cache.entryList(QDir::Files, QDir::Name)) {
      for (const ArtworkRole& role : kArtworkRoles) {
        if ((game->*role.field).isEmpty() && name.startsWith(role.cachePrefix, Qt::CaseInsensitive))
          game->*role.field = cache.absoluteFilePath(name);
      }
      if (header.isEmpty() && name.startsWith(QLatin1String("header."), Qt::CaseInsensitive))
        header = name;
    }
    if (game->heroPath.isEmpty() && !header.isEmpty())
      game->heroPath = cache.absoluteFilePath(header);
    if (hasAllArtwork(*game))
      return;

    QStringList missing;
    for (const ArtworkRole& role : kArtworkRoles) {
      if ((game->*role.field).isEmpty())
        missing.append(role.fallbackName.toString());
    }
    QDirIterator iterator(cache.path(), missing, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
      const QString path = iterator.next();
      const QString name = iterator.fileName();
      for (const ArtworkRole& role : kArtworkRoles) {
        if ((game->*role.field).isEmpty() &&
            name.compare(role.fallbackName, Qt::CaseInsensitive) == 0)
          game->*role.field = path;
      }
      if (hasAllArtwork(*game))
        return;
    }
  }
}
} // namespace

bool SteamScanner::isToolTitle(const QString& name) {
  const QString normalized = name.trimmed().toLower();
  return normalized.startsWith(QStringLiteral("proton ")) ||
         normalized.startsWith(QStringLiteral("steam linux runtime")) ||
         normalized.startsWith(QStringLiteral("steamworks common redistributables")) ||
         normalized.startsWith(QStringLiteral("steam runtime"));
}

QStringList SteamScanner::discoverSteamRoots() {
  const QString home = QDir::homePath();
  QStringList candidates = {
      home + QStringLiteral("/.local/share/Steam"),
      home + QStringLiteral("/.steam/steam"),
      home + QStringLiteral("/.var/app/com.valvesoftware.Steam/data/Steam"),
  };
  QStringList roots;
  for (const QString& candidate : candidates) {
    if (QFileInfo::exists(candidate + QStringLiteral("/steamapps"))) {
      const QString canonical = QFileInfo(candidate).canonicalFilePath();
      roots.append(canonical.isEmpty() ? cleanPath(candidate) : canonical);
    }
  }
  roots.removeDuplicates();
  return roots;
}

SteamScanResult SteamScanner::scan(const QStringList& steamRoots) {
  SteamScanResult result;
  result.steamRoots = steamRoots;
  const QList<SteamUser> users = steamUsers(steamRoots);
  const QHash<QString, Activity> activity = readActivity(users);
  const QHash<QString, AchievementCache> achievementCaches = readAchievementCaches(users);
  QSet<QString> importedIds;
  const QList<GridIndex> grids = indexGrids(users);

  for (const QString& steamRoot : steamRoots) {
    const QStringList discoveredLibraries =
        libraryPathsForRoot(steamRoot, &result.warnings, &result.incomplete);
    result.libraryPaths.append(discoveredLibraries);
    for (const QString& library : discoveredLibraries) {
      QDir steamapps(library + QStringLiteral("/steamapps"));
      if (!steamapps.exists() || !QFileInfo(steamapps.path()).isReadable()) {
        // An unplugged drive or a stale entry left in libraryfolders.vdf. Warn and keep its
        // cached games; Settings can forget a library that is gone for good.
        result.warnings.append(QStringLiteral("Steam library is unavailable, skipping: %1").arg(library));
        result.unavailableLibraries.append(cleanPath(library));
        continue;
      }
      const QStringList manifests =
          steamapps.entryList({QStringLiteral("appmanifest_*.acf")}, QDir::Files, QDir::Name);
      for (const QString& filename : manifests) {
        ValveKeyValues parsed;
        QString error;
        const QString manifest = steamapps.absoluteFilePath(filename);
        if (!ValveKeyValuesParser::parseFile(manifest, &parsed, &error)) {
          result.warnings.append(QStringLiteral("Could not read %1: %2").arg(manifest, error));
          result.unreadableManifests.append(manifest);
          continue;
        }
        const ValveKeyValues* app = parsed.object(QStringLiteral("AppState"));
        if (app == nullptr) {
          result.warnings.append(QStringLiteral("Missing AppState in %1").arg(manifest));
          result.unreadableManifests.append(manifest);
          continue;
        }
        const QString appId = app->value(QStringLiteral("appid"));
        const QString name = app->value(QStringLiteral("name")).trimmed();
        const int stateFlags = app->value(QStringLiteral("StateFlags")).toInt();
        if (appId.isEmpty() || name.isEmpty() || (stateFlags & 4) == 0 || isToolTitle(name) ||
            importedIds.contains(appId)) {
          continue;
        }

        const Activity gameActivity = activity.value(appId);
        const AchievementCache achievementCache = achievementCaches.value(appId);
        SteamGameRecord game{
            .appId = appId,
            .title = name,
            .installDirectory = app->value(QStringLiteral("installdir")),
            .libraryPath = cleanPath(library),
            .manifestPath = manifest,
            .coverPath = {},
            .heroPath = {},
            .logoPath = {},
            .lastPlayed = gameActivity.lastPlayed,
            .playtimeMinutes = gameActivity.playtimeMinutes,
            .achievementsUnlocked = achievementCache.unlocked,
            .achievementsTotal = achievementCache.total,
            .achievements = achievementCache.achievements,
        };
        resolveArtwork(&game, steamRoots, grids);
        result.games.append(game);
        importedIds.insert(appId);
      }
    }
  }

  importNonSteamShortcuts(steamRoots, users, activity, grids, &importedIds, &result);

  result.libraryPaths.removeDuplicates();
  result.unavailableLibraries.removeDuplicates();

  std::sort(result.games.begin(), result.games.end(), [](const auto& left, const auto& right) {
    return left.title.localeAwareCompare(right.title) < 0;
  });
  return result;
}

QString SteamScanner::protonPrefixPath(const QString& installPath, const QString& appId) {
  const QString library = libraryFromInstallPath(installPath);
  // A manifest value can carry surrounding whitespace; trim before the check so
  // the segment that reaches the path is only ever digits.
  const QString id = appId.trimmed();
  if (library.isEmpty() || !isSteamAppId(id)) {
    return {};
  }
  return library + QStringLiteral("/steamapps/compatdata/") + id + QStringLiteral("/pfx");
}

QString SteamScanner::protonPrefix(const QString& installPath, const QString& appId) {
  const QString prefix = protonPrefixPath(installPath, appId);
  return !prefix.isEmpty() && QFileInfo(prefix).isDir() ? prefix : QString{};
}
