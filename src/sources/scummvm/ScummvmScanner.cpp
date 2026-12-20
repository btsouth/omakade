#include "sources/scummvm/ScummvmScanner.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace {
constexpr qint64 kMaxIniBytes = 512 * 1024;
constexpr int kMaxGames = 1000;

bool validTargetId(const QString& id) {
  // Refuse leading '-' so target IDs are never parsed as ScummVM CLI options.
  static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9._:][A-Za-z0-9._:-]{0,127}$"));
  return re.match(id).hasMatch();
}
} // namespace

ScummvmScanner::Options ScummvmScanner::defaultOptions() {
  const QString home = QDir::homePath();
  const QString cfgHome = qEnvironmentVariable("XDG_CONFIG_HOME");
  const QString cfgDir = cfgHome.isEmpty() ? home + QStringLiteral("/.config") : cfgHome;
  return {
      .configPaths =
          {cfgDir + QStringLiteral("/scummvm/scummvm.ini"),
           home + QStringLiteral("/.var/app/org.scummvm.ScummVM/config/scummvm/scummvm.ini")},
      .scummvmExecutable = QStandardPaths::findExecutable(QStringLiteral("scummvm")),
      .flatpakExecutable = QStandardPaths::findExecutable(QStringLiteral("flatpak")),
  };
}

LauncherScanResult ScummvmScanner::scan(const Options& options) {
  LauncherScanResult result;
  QSet<QString> seenIds;

  for (const QString& cfgPath : options.configPaths) {
    if (cfgPath.isEmpty()) continue;
    const QFileInfo info(cfgPath);
    if (!info.exists()) continue;
    if (!info.isFile() || info.isSymLink() || !info.isReadable()) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("ScummVM config could not be read: %1").arg(cfgPath));
      continue;
    }
    if (info.size() > kMaxIniBytes) {
      result.partial = true;
      result.warnings.append(QStringLiteral("Skipped oversized ScummVM config: %1").arg(cfgPath));
      continue;
    }
    QFile f(cfgPath);
    if (!f.open(QIODevice::ReadOnly)) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("Could not open ScummVM config: %1").arg(cfgPath));
      continue;
    }
    const QString canonical = QDir::cleanPath(info.canonicalFilePath());
    const bool isFlatpak =
        QDir::cleanPath(cfgPath).contains(QStringLiteral("/.var/app/org.scummvm.ScummVM/")) ||
        canonical.contains(QStringLiteral("/.var/app/org.scummvm.ScummVM/"));
    const QString configScope = QString::fromLatin1(
        QCryptographicHash::hash(canonical.toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
    const QString exe = isFlatpak ? options.flatpakExecutable : options.scummvmExecutable;
    result.roots.append(canonical);

    QString section;
    QHash<QString, QString> fields;
    int scanned = 0;

    const auto flushSection = [&] {
      if (section.isEmpty() || section.compare(QStringLiteral("scummvm"), Qt::CaseInsensitive) == 0 ||
          section.compare(QStringLiteral("cloud"), Qt::CaseInsensitive) == 0) {
        return;
      }
      if (!validTargetId(section)) return;
      const QString gamePath = fields.value(QStringLiteral("path")).trimmed();
      if (gamePath.isEmpty()) return;
      if (scanned >= kMaxGames) return;

      const QString gameId = QStringLiteral("scummvm:%1:%2").arg(configScope, section);
      if (seenIds.contains(gameId)) return;
      seenIds.insert(gameId);
      ++scanned;

      const QString title = fields.value(QStringLiteral("description")).trimmed();
      QStringList args;
      if (isFlatpak) {
        args << QStringLiteral("run") << QStringLiteral("org.scummvm.ScummVM");
      }
      args << section;

      LauncherGameRecord rec;
      rec.gameId = gameId;
      rec.title = title.isEmpty() ? section : title;
      rec.subtitle = isFlatpak ? QStringLiteral("ScummVM · Flatpak") : QStringLiteral("ScummVM");
      rec.path = QDir::cleanPath(gamePath);
      rec.executable = exe;
      rec.arguments = args;
      rec.directory = rec.path;
      rec.flatpak = isFlatpak;
      result.games.append(std::move(rec));
    };

    const QByteArray bytes = f.read(kMaxIniBytes);
    for (const QByteArray& rawLine : bytes.split('\n')) {
      const QString line = QString::fromUtf8(rawLine).trimmed();
      if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';'))) {
        continue;
      }
      if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
        flushSection();
        section = line.mid(1, line.size() - 2).trimmed();
        fields.clear();
        continue;
      }
      const qsizetype eq = line.indexOf(QLatin1Char('='));
      if (eq <= 0) continue;
      fields.insert(line.left(eq).trimmed().toLower(), line.mid(eq + 1).trimmed());
    }
    flushSection();
  }
  result.roots.removeDuplicates();
  return result;
}
