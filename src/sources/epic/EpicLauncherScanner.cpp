#include "sources/epic/EpicLauncherScanner.h"

#include "tracking/EpicGames.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace EpicLauncherScanner {

namespace {
enum class ReadResult { Ok, Missing, Unreadable, TooLarge };

ReadResult readCapped(const QString& path, qint64 cap, QByteArray* contents) {
  const QFileInfo info(path);
  if (!info.exists()) return ReadResult::Missing;
  // Only a regular file: opening a FIFO or a device would block or never end.
  if (!info.isFile()) return ReadResult::Unreadable;
  if (info.size() > cap) return ReadResult::TooLarge;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return ReadResult::Unreadable;
  *contents = file.read(cap + 1);
  return contents->size() > cap ? ReadResult::TooLarge : ReadResult::Ok;
}

bool truthy(const QJsonValue& value) {
  if (value.isBool()) return value.toBool();
  if (value.isString()) return !value.toString().isEmpty();
  if (value.isDouble()) return value.toDouble() != 0;
  return !value.isNull() && !value.isUndefined();
}
} // namespace

Options defaultOptions() {
#if defined(Q_PROCESSOR_X86_64)
  const QString launcher = QStandardPaths::findExecutable(QStringLiteral("EpicGamesLauncher"));
#else
  // The launcher is published for x86_64 only.
  const QString launcher;
#endif
  return {.dataRoot = EpicGames::dataRoot(),
          .launcherPath = launcher,
          .imageCache = QDir::cleanPath(
              QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
              QStringLiteral("/com.epicgames.eglv2/images"))};
}

QVector<Installation> parseInstallations(const QByteArray& contents, QStringList* warnings) {
  QList<QByteArray> lines = contents.split('\n');
  while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
  QHash<QString, QJsonObject> latest;
  // The line each installation was last written on, so the result keeps the write order.
  QHash<QString, qsizetype> lastLine;
  for (qsizetype index = 0; index < lines.size(); ++index) {
    const QByteArray line = lines.at(index).trimmed();
    if (line.isEmpty()) continue;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
      // The launcher appends, so a line cut short by a crash or a write in progress is the
      // last one. That is not worth a warning; a broken line anywhere else is.
      if (index != lines.size() - 1 && warnings != nullptr)
        warnings->append(QStringLiteral("Skipped an unreadable line %1 in installations.jsonl")
                             .arg(index + 1));
      continue;
    }
    const QJsonObject record = document.object();
    const QString id = record.value(QStringLiteral("installationId")).toString();
    // The header line, and anything else that is not an installation record.
    if (id.isEmpty()) continue;
    lastLine.insert(id, index);
    latest.insert(id, record);
  }
  QStringList order = lastLine.keys();
  std::sort(order.begin(), order.end(), [&lastLine](const QString& left, const QString& right) {
    return lastLine.value(left) < lastLine.value(right);
  });
  QVector<Installation> installs;
  for (const QString& id : std::as_const(order)) {
    const QJsonObject record = latest.value(id);
    if (record.value(QStringLiteral("complete")).toBool() != true) continue;
    if (truthy(record.value(QStringLiteral("parentInstallationId"))) ||
        truthy(record.value(QStringLiteral("isFab"))) ||
        truthy(record.value(QStringLiteral("preload"))))
      continue;
    Installation install{.installationId = id,
                         .appName = record.value(QStringLiteral("artifactId")).toString(),
                         .nameSpace = record.value(QStringLiteral("namespace")).toString(),
                         .itemId = record.value(QStringLiteral("itemId")).toString(),
                         .directory = record.value(QStringLiteral("dir")).toString()};
    if (!EpicGames::validId(install.appName) || !EpicGames::validId(install.nameSpace) ||
        !EpicGames::validId(install.itemId) || !QDir::isAbsolutePath(install.directory)) {
      if (warnings != nullptr)
        warnings->append(QStringLiteral("Skipped an install with an invalid id or folder"));
      continue;
    }
    install.directory = QDir::cleanPath(install.directory);
    installs.append(install);
  }
  return installs;
}

QHash<QString, CatalogItem> catalogItems(const QByteArray& contents) {
  static const QRegularExpression md5(
      QRegularExpression::anchoredPattern(QStringLiteral("[0-9a-f]{32}")));
  QHash<QString, CatalogItem> items;
  const QJsonObject entries =
      QJsonDocument::fromJson(contents).object().value(QStringLiteral("items")).toObject();
  for (auto it = entries.begin(); it != entries.end(); ++it) {
    const QJsonObject item = it.value().toObject().value(QStringLiteral("item")).toObject();
    CatalogItem entry{.title = item.value(QStringLiteral("title")).toString().simplified(),
                      .coverMd5 = {}, .heroMd5 = {}};
    for (const QJsonValue& value : item.value(QStringLiteral("keyImages")).toArray()) {
      const QJsonObject image = value.toObject();
      const QString hash = image.value(QStringLiteral("md5")).toString();
      if (!md5.match(hash).hasMatch()) continue;
      const QString type = image.value(QStringLiteral("type")).toString();
      if (type == QStringLiteral("DieselGameBoxTall")) entry.coverMd5 = hash;
      else if (type == QStringLiteral("DieselGameBox")) entry.heroMd5 = hash;
    }
    if (!entry.title.isEmpty() || !entry.coverMd5.isEmpty()) items.insert(it.key(), entry);
  }
  return items;
}

QHash<QString, QString> libraryTitles(const QByteArray& contents) {
  QHash<QString, QString> titles;
  const QJsonArray items =
      QJsonDocument::fromJson(contents).object().value(QStringLiteral("items")).toArray();
  for (const QJsonValue& value : items) {
    const QJsonObject item = value.toObject();
    const QString appName = item.value(QStringLiteral("appId"))
                                .toObject()
                                .value(QStringLiteral("appName"))
                                .toString();
    const QString title = item.value(QStringLiteral("title")).toString().simplified();
    if (!appName.isEmpty() && !title.isEmpty()) titles.insert(appName, title);
  }
  return titles;
}

LauncherScanResult scan(const Options& options) {
  LauncherScanResult result;
  const QString root = QDir::cleanPath(options.dataRoot);
  const bool rootExists = !options.dataRoot.isEmpty() && QFileInfo(root).isDir();
  if (!rootExists && options.launcherPath.isEmpty()) return result;
  result.roots.append(rootExists ? root : options.launcherPath);
  if (!rootExists) return result;

  QByteArray registry;
  switch (readCapped(root + QStringLiteral("/installations.jsonl"), kMaxRegistryBytes, &registry)) {
  case ReadResult::Missing:
    // A launcher with nothing installed yet has no registry.
    return result;
  case ReadResult::TooLarge:
    result.warnings.append(QStringLiteral("installations.jsonl is larger than Omakade reads"));
    result.incomplete = true;
    return result;
  case ReadResult::Unreadable:
    result.warnings.append(QStringLiteral("Could not read installations.jsonl"));
    result.incomplete = true;
    return result;
  case ReadResult::Ok:
    break;
  }
  if (registry.count('\n') > kMaxRegistryLines) {
    result.warnings.append(QStringLiteral("installations.jsonl has more lines than Omakade reads"));
    result.incomplete = true;
    return result;
  }
  const QVector<Installation> installs = parseInstallations(registry, &result.warnings);

  QHash<QString, CatalogItem> catalog;
  QByteArray contents;
  if (readCapped(root + QStringLiteral("/cache/prod/catalog-cache.json"), kMaxCacheBytes,
                 &contents) == ReadResult::Ok)
    catalog = catalogItems(contents);
  // Box art the launcher has already downloaded, by the md5 the catalog names it with.
  const auto cachedImage = [&options](const QString& md5) {
    if (md5.isEmpty() || options.imageCache.isEmpty()) return QString{};
    const QString path = options.imageCache + QLatin1Char('/') + md5 + QStringLiteral(".jpg");
    return QFileInfo(path).isFile() ? path : QString{};
  };
  QHash<QString, QString> library;
  const QDir accounts(root + QStringLiteral("/cache/prod/account"));
  for (const QString& account : accounts.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    contents.clear();
    if (readCapped(accounts.filePath(account + QStringLiteral("/library-cache.json")),
                   kMaxCacheBytes, &contents) == ReadResult::Ok) {
      const QHash<QString, QString> titles = libraryTitles(contents);
      for (auto it = titles.begin(); it != titles.end(); ++it)
        if (!library.contains(it.key())) library.insert(it.key(), it.value());
    }
  }

  // One game per app name; a later install of the same app replaces an earlier one.
  QHash<QString, qsizetype> byApp;
  for (const Installation& install : installs) {
    if (!QFileInfo(install.directory).isDir()) continue;
    const CatalogItem item = catalog.value(install.itemId);
    QString title = item.title;
    if (title.isEmpty()) title = library.value(install.appName);
    if (title.isEmpty()) title = QFileInfo(install.directory).fileName();
    LauncherGameRecord record{.gameId = install.appName,
                              .title = title,
                              .system = {},
                              .subtitle = EpicGames::kSource,
                              .path = install.directory,
                              .serial = fullAppId(install),
                              .coverPath = cachedImage(item.coverMd5),
                              .heroPath = cachedImage(item.heroMd5),
                              .executable = options.launcherPath,
                              .arguments = {},
                              .directory = {},
                              .desktopEntry = {},
                              .link = {}};
    if (const auto existing = byApp.constFind(install.appName); existing != byApp.cend()) {
      result.games[*existing] = record;
    } else {
      byApp.insert(install.appName, result.games.size());
      result.games.append(record);
    }
  }
  return result;
}

QString fullAppId(const Installation& installation) {
  return installation.nameSpace + QLatin1Char(':') + installation.itemId + QLatin1Char(':') +
         installation.appName;
}

QString launchUri(const QString& appId) {
  const QStringList parts = appId.split(QLatin1Char(':'));
  if (parts.size() != 1 && parts.size() != 3) return {};
  for (const QString& part : parts)
    if (!EpicGames::validId(part)) return {};
  return QStringLiteral("com.epicgames.launcher://apps/%1?action=launch&silent=true")
      .arg(parts.join(QStringLiteral("%3A")));
}

} // namespace EpicLauncherScanner
