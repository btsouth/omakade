#include "sources/vibes/GameVibesScanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {
constexpr int kMaximumGames = 2000;
constexpr int kMaximumTitle = 128;
constexpr int kMaximumDescription = 256;

QString decodeEntities(const QString& text) {
  static const QHash<QString, QString> named = {
      {QStringLiteral("amp"), QStringLiteral("&")},   {QStringLiteral("lt"), QStringLiteral("<")},
      {QStringLiteral("gt"), QStringLiteral(">")},    {QStringLiteral("quot"), QStringLiteral("\"")},
      {QStringLiteral("apos"), QStringLiteral("'")},  {QStringLiteral("nbsp"), QStringLiteral(" ")},
      {QStringLiteral("mdash"), QString(QChar(0x2014))}, {QStringLiteral("ndash"), QString(QChar(0x2013))},
      {QStringLiteral("hellip"), QString(QChar(0x2026))}, {QStringLiteral("copy"), QString(QChar(0x00a9))}};
  static const QRegularExpression entity(QStringLiteral("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z]{2,8});"));
  QString result;
  qsizetype last = 0;
  for (auto it = entity.globalMatch(text); it.hasNext();) {
    const auto match = it.next();
    result += text.mid(last, match.capturedStart() - last);
    const QString body = match.captured(1);
    QString replacement = match.captured(0);
    if (body.startsWith(QLatin1Char('#'))) {
      bool ok = false;
      const bool hex = body.size() > 1 && (body.at(1) == QLatin1Char('x') || body.at(1) == QLatin1Char('X'));
      const uint code = hex ? body.mid(2).toUInt(&ok, 16) : body.mid(1).toUInt(&ok, 10);
      if (ok && code > 0 && code <= 0x10ffff && (code < 0xd800 || code > 0xdfff)) {
        const char32_t character = code;
        replacement = QString::fromUcs4(&character, 1);
      }
    } else if (named.contains(body)) {
      replacement = named.value(body);
    }
    result += replacement;
    last = match.capturedEnd();
  }
  result += text.mid(last);
  return result;
}

QString cleaned(const QString& text, int cap) {
  QString value = decodeEntities(text).simplified();
  // Control characters never reach a label.
  value.removeIf([](QChar character) { return character.category() == QChar::Other_Control; });
  return value.left(cap).trimmed();
}

QByteArray readHead(const QString& path, qint64 bytes) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return file.read(bytes);
}

struct Folder {
  QString name;
  QString directory;
};
} // namespace

QString GameVibesScanner::omarchyRoot() {
  const QString configured = qEnvironmentVariable("OMARCHY_PATH");
  return QDir::cleanPath(configured.isEmpty() ? QStringLiteral("/usr/share/omarchy") : configured);
}

GameVibesScanner::Options GameVibesScanner::defaultOptions() {
  const QString root = omarchyRoot();
  QString launcher = QStandardPaths::findExecutable(QStringLiteral("omarchy-games-vibes-launch"));
  // Omakade can start from a desktop entry whose PATH lacks Omarchy's own bin folder.
  if (launcher.isEmpty()) {
    const QFileInfo bundled(root + QStringLiteral("/bin/omarchy-games-vibes-launch"));
    if (bundled.isFile() && bundled.isExecutable()) launcher = bundled.absoluteFilePath();
  }
  return {.launcher = launcher,
          .shippedDirectory = root + QStringLiteral("/default/games/vibes"),
          .userDirectory = QDir::homePath() + QStringLiteral("/Games/vibes"),
          .workingDirectory = QDir::homePath()};
}

bool GameVibesScanner::validName(const QString& name) {
  static const QRegularExpression pattern(QStringLiteral("^[a-z0-9][a-z0-9-]*$"));
  return name.size() <= 128 && pattern.match(name).hasMatch();
}

GameVibesScanner::PageInfo GameVibesScanner::pageInfo(const QByteArray& head) {
  const QString text = QString::fromUtf8(head);
  PageInfo info;
  static const QRegularExpression title(QStringLiteral("<title(?:\\s[^>]*)?>(.*?)</title\\s*>"),
                                        QRegularExpression::CaseInsensitiveOption |
                                            QRegularExpression::DotMatchesEverythingOption);
  info.title = cleaned(title.match(text).captured(1), kMaximumTitle);
  static const QRegularExpression meta(QStringLiteral("<meta\\s[^>]*>"), QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression attribute(
      QStringLiteral("([a-zA-Z-]+)\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)')"));
  for (auto tags = meta.globalMatch(text); tags.hasNext();) {
    const QString tag = tags.next().captured(0);
    QString name, content;
    bool hasContent = false;
    for (auto attributes = attribute.globalMatch(tag); attributes.hasNext();) {
      const auto match = attributes.next();
      const QString key = match.captured(1).toLower();
      const QString value = match.capturedStart(2) >= 0 ? match.captured(2) : match.captured(3);
      if (key == QLatin1String("name")) name = value.trimmed().toLower();
      if (key == QLatin1String("content")) {
        content = value;
        hasContent = true;
      }
    }
    if (name == QLatin1String("description") && hasContent) {
      info.description = cleaned(content, kMaximumDescription);
      break;
    }
  }
  return info;
}

LauncherScanResult GameVibesScanner::scan(const Options& options) {
  LauncherScanResult result;
  const QFileInfo launcher(options.launcher);
  if (options.launcher.isEmpty() || !launcher.isFile() || !launcher.isExecutable()) return result;
  result.roots.append(QDir::cleanPath(launcher.absoluteFilePath()));

  // Every name the launcher would open from the user's folder, linked or not, hides the
  // shipped game of that name: it is the game the launcher actually runs.
  QHash<QString, Folder> games;
  QStringList userNames;
  const QFileInfo userRoot(options.userDirectory);
  if (!options.userDirectory.isEmpty() && userRoot.exists()) {
    if (!userRoot.isDir() || !userRoot.isReadable()) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("Game folder is unavailable: %1").arg(options.userDirectory));
    } else {
      result.roots.append(QDir::cleanPath(userRoot.absoluteFilePath()));
      const QDir directory(options.userDirectory);
      for (const QFileInfo& entry :
           directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System, QDir::Name)) {
        const QString name = entry.fileName();
        const QFileInfo page(entry.absoluteFilePath() + QStringLiteral("/index.html"));
        if (!validName(name) || !page.isFile()) continue;
        userNames.append(name);
        // Omakade does not follow links the user made into its library.
        if (entry.isSymLink() || page.isSymLink()) continue;
        games.insert(name, {name, QDir::cleanPath(entry.absoluteFilePath())});
      }
    }
  }
  const QFileInfo shippedRoot(options.shippedDirectory);
  if (!options.shippedDirectory.isEmpty() && shippedRoot.isDir()) {
    result.roots.append(QDir::cleanPath(shippedRoot.absoluteFilePath()));
    const QDir directory(options.shippedDirectory);
    for (const QFileInfo& entry : directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
      const QString name = entry.fileName();
      if (!validName(name) || userNames.contains(name) ||
          !QFileInfo(entry.absoluteFilePath() + QStringLiteral("/index.html")).isFile())
        continue;
      games.insert(name, {name, QDir::cleanPath(entry.absoluteFilePath())});
    }
  }

  QStringList names = games.keys();
  names.sort();
  if (names.size() > kMaximumGames) {
    result.incomplete = true;
    result.warnings.append(QStringLiteral("Stopped reading Game Vibes after %1 games").arg(kMaximumGames));
    names = names.mid(0, kMaximumGames);
  }
  const QString workingDirectory =
      options.workingDirectory.isEmpty() ? QDir::homePath() : options.workingDirectory;
  for (const QString& name : std::as_const(names)) {
    const Folder folder = games.value(name);
    const QString page = folder.directory + QStringLiteral("/index.html");
    const QByteArray head = readHead(page, kControllerBytes);
    if (head.isEmpty() && QFileInfo(page).size() > 0) {
      result.warnings.append(QStringLiteral("Could not read %1").arg(page));
      continue;
    }
    const PageInfo info = pageInfo(head.left(kMetadataBytes));
    const QFileInfo icon(folder.directory + QStringLiteral("/icon.svg"));
    LauncherGameRecord record{.gameId = name,
                              .title = info.title.isEmpty() ? name : info.title,
                              .system = {},
                              .subtitle = info.description.isEmpty() ? QStringLiteral("Game Vibes")
                                                                     : info.description,
                              .path = folder.directory,
                              .serial = {},
                              .coverPath = icon.isFile() && !icon.isSymLink() ? icon.absoluteFilePath() : QString{},
                              .heroPath = {},
                              .executable = QDir::cleanPath(launcher.absoluteFilePath()),
                              .arguments = {name},
                              .directory = workingDirectory,
                              .desktopEntry = {},
                              .link = {},
                              .keyboardOnly = !head.contains("getGamepads")};
    result.games.append(record);
  }
  return result;
}
