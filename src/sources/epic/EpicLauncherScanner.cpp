#include "sources/epic/EpicLauncherScanner.h"

#include "tracking/EpicGames.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace EpicLauncherScanner {

namespace {
enum class ReadResult { Ok, Missing, Unreadable, TooLarge };

ReadResult readCapped(const QString& path, qint64 cap, QByteArray* contents) {
  const QFileInfo info(path);
  if (!info.exists()) return ReadResult::Missing;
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
  return {.dataRoot = EpicGames::dataRoot(), .launcherPath = launcher};
}

QVector<Installation> parseInstallations(const QByteArray& contents, QStringList* warnings) {
  QList<QByteArray> lines = contents.split('\n');
  while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
  QHash<QString, QJsonObject> latest;
  QStringList order;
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
    order.removeAll(id);
    order.append(id);
    latest.insert(id, record);
  }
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

QHash<QString, QString> catalogTitles(const QByteArray& contents) {
  QHash<QString, QString> titles;
  const QJsonObject items =
      QJsonDocument::fromJson(contents).object().value(QStringLiteral("items")).toObject();
  for (auto it = items.begin(); it != items.end(); ++it) {
    const QJsonObject item = it.value().toObject().value(QStringLiteral("item")).toObject();
    const QString title = item.value(QStringLiteral("title")).toString().simplified();
    if (!title.isEmpty()) titles.insert(it.key(), title);
  }
  return titles;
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

  QHash<QString, QString> catalog;
  QByteArray contents;
  if (readCapped(root + QStringLiteral("/cache/prod/catalog-cache.json"), kMaxCacheBytes,
                 &contents) == ReadResult::Ok)
    catalog = catalogTitles(contents);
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
    QString title = catalog.value(install.itemId);
    if (title.isEmpty()) title = library.value(install.appName);
    if (title.isEmpty()) title = QFileInfo(install.directory).fileName();
    LauncherGameRecord record{.gameId = install.appName,
                              .title = title,
                              .system = {},
                              .subtitle = {},
                              .path = install.directory,
                              .serial = fullAppId(install),
                              .coverPath = {},
                              .heroPath = {},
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
  return QStringLiteral("com.epicgames.launcher://apps/%1?action=launch")
      .arg(parts.join(QStringLiteral("%3A")));
}

} // namespace EpicLauncherScanner
