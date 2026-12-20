#include "sources/bottles/BottlesScanner.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace {
constexpr qint64 kMaxYamlBytes = 512 * 1024;
constexpr int kMaxBottles = 200;
constexpr int kMaxPrograms = 500;

QString unquoteYamlScalar(QString value) {
  value = value.trimmed();
  if (value.size() >= 2 && value.startsWith(QLatin1Char('\'')) &&
      value.endsWith(QLatin1Char('\''))) {
    QString inner = value.mid(1, value.size() - 2);
    inner.replace(QStringLiteral("''"), QStringLiteral("'"));
    return inner;
  }
  if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) &&
      value.endsWith(QLatin1Char('"'))) {
    const QString inner = value.mid(1, value.size() - 2);
    QString decoded;
    decoded.reserve(inner.size());
    for (qsizetype i = 0; i < inner.size(); ++i) {
      if (inner.at(i) == QLatin1Char('\\') && i + 1 < inner.size()) {
        const QChar next = inner.at(++i);
        if (next == QLatin1Char('"')) decoded.append(QLatin1Char('"'));
        else if (next == QLatin1Char('\\')) decoded.append(QLatin1Char('\\'));
        else if (next == QLatin1Char('n')) decoded.append(QLatin1Char('\n'));
        else if (next == QLatin1Char('t')) decoded.append(QLatin1Char('\t'));
        else decoded.append(next);
      } else {
        decoded.append(inner.at(i));
      }
    }
    return decoded;
  }
  return value;
}

QString boundedBottlesGameId(bool isFlatpak, const QString& bottleName, const QString& progKey) {
  const QString raw = QStringLiteral("bottles:%1:%2:%3")
                          .arg(isFlatpak ? QStringLiteral("flatpak") : QStringLiteral("native"),
                               bottleName, progKey);
  if (raw.size() <= 160) return raw;
  const QString digest = QString::fromLatin1(
      QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
  return QStringLiteral("bottles:%1:%2:%3")
      .arg(isFlatpak ? QStringLiteral("flatpak") : QStringLiteral("native"),
           bottleName.left(48), digest);
}

int leadingSpaces(const QString& line) {
  int count = 0;
  while (count < line.size() && line.at(count) == QLatin1Char(' ')) ++count;
  return count;
}

bool containsYamlAnchorOrAlias(const QString& text) {
  // Refuse YAML anchors (&name) and aliases (*name) in key/value positions to prevent
  // alias-expansion attacks and ensure predictable bounded parsing.
  static const QRegularExpression anchor(QStringLiteral("(?:^|:\\s+)[&*][A-Za-z0-9_-]+"),
                                         QRegularExpression::MultilineOption);
  return anchor.match(text).hasMatch();
}

bool isBattleNetDuplicate(const QString& name, const QString& executable, const QString& path) {
  const QString exeLower = QFileInfo(executable).fileName().toLower();
  const QString pathLower = path.toLower();
  const QString nameLower = name.toLower();
  return exeLower == QLatin1String("battle.net.exe") ||
         exeLower == QLatin1String("battle.net launcher.exe") ||
         pathLower.contains(QStringLiteral("battle.net")) ||
         nameLower == QLatin1String("battle.net");
}

struct BottleProgram {
  QString id;
  QString name;
  QString path;
  QString executable;
  QString folder;
  bool removed = false;
};

struct ParsedBottle {
  QString name;
  QVector<BottleProgram> programs;
  bool ok = true;
  QString warning;
};

ParsedBottle parseBottleYaml(const QByteArray& bytes, const QString& fallbackName,
                             const QString& filePath) {
  ParsedBottle out;
  out.name = fallbackName;
  const QString text = QString::fromUtf8(bytes);
  if (containsYamlAnchorOrAlias(text)) {
    out.ok = false;
    out.warning = QStringLiteral("Refused Bottles config containing YAML anchors: %1").arg(filePath);
    return out;
  }

  bool inExternal = false;
  int externalIndent = -1;
  int programIndent = -1;
  BottleProgram current;
  bool hasCurrent = false;

  const auto flushProgram = [&] {
    if (!hasCurrent) return;
    if (!current.removed && !current.name.isEmpty()) {
      out.programs.append(current);
    }
    current = {};
    hasCurrent = false;
  };

  for (const QString& rawLine : text.split(QLatin1Char('\n'))) {
    QString line = rawLine;
    if (line.endsWith(QLatin1Char('\r'))) line.chop(1);
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))) continue;
    const int indent = leadingSpaces(line);
    const qsizetype colon = trimmed.indexOf(QLatin1Char(':'));
    if (colon <= 0) continue;
    const QString key = unquoteYamlScalar(trimmed.left(colon));
    const QString val = unquoteYamlScalar(trimmed.mid(colon + 1));

    if (indent == 0) {
      flushProgram();
      inExternal = false;
      programIndent = -1;
      if (key == QLatin1String("Name") && !val.isEmpty()) {
        out.name = val;
      } else if (key == QLatin1String("External_Programs")) {
        inExternal = true;
        externalIndent = 0;
      }
      continue;
    }

    if (!inExternal) continue;
    if (indent <= externalIndent) {
      flushProgram();
      inExternal = false;
      continue;
    }

    if (programIndent < 0 || indent == programIndent) {
      flushProgram();
      programIndent = indent;
      current = {};
      current.id = key;
      hasCurrent = true;
      continue;
    }

    if (hasCurrent && indent > programIndent) {
      if (key == QLatin1String("name")) current.name = val;
      else if (key == QLatin1String("path")) current.path = val;
      else if (key == QLatin1String("executable")) current.executable = val;
      else if (key == QLatin1String("folder")) current.folder = val;
      else if (key == QLatin1String("id") && !val.isEmpty()) current.id = val;
      else if (key == QLatin1String("removed")) {
        current.removed = val.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
      }
    }
  }
  flushProgram();
  return out;
}
} // namespace

BottlesScanner::Options BottlesScanner::defaultOptions() {
  const QString home = QDir::homePath();
  const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
  const QString shareDir = dataHome.isEmpty() ? home + QStringLiteral("/.local/share") : dataHome;
  return {
      .bottleRoots =
          {shareDir + QStringLiteral("/bottles/bottles"),
           home + QStringLiteral("/.var/app/com.usebottles.bottles/data/bottles/bottles")},
      .bottlesCli = QStandardPaths::findExecutable(QStringLiteral("bottles-cli")),
      .flatpakExecutable = QStandardPaths::findExecutable(QStringLiteral("flatpak")),
  };
}

LauncherScanResult BottlesScanner::scan(const Options& options) {
  LauncherScanResult result;
  QSet<QString> seenIds;
  int totalPrograms = 0;

  for (const QString& rawRoot : options.bottleRoots) {
    if (rawRoot.isEmpty()) continue;
    const QFileInfo rootInfo(rawRoot);
    if (!rootInfo.exists()) continue;
    if (!rootInfo.isDir() || !rootInfo.isReadable()) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("Bottles folder could not be read: %1").arg(rawRoot));
      continue;
    }
    const QString cleanRoot = QDir::cleanPath(rootInfo.canonicalFilePath());
    const bool isFlatpak =
        cleanRoot.contains(QStringLiteral("/.var/app/com.usebottles.bottles/")) ||
        QDir::cleanPath(rootInfo.absoluteFilePath())
            .contains(QStringLiteral("/.var/app/com.usebottles.bottles/"));
    const QString exe = isFlatpak ? options.flatpakExecutable : options.bottlesCli;
    result.roots.append(cleanRoot);

    const QFileInfoList bottleDirs =
        QDir(cleanRoot).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    int scannedBottles = 0;
    for (const QFileInfo& bottleDir : bottleDirs) {
      if (scannedBottles++ >= kMaxBottles) {
        result.partial = true;
        result.warnings.append(QStringLiteral("Stopped reading Bottles after %1 bottles").arg(kMaxBottles));
        break;
      }
      const QString ymlPath = bottleDir.filePath() + QStringLiteral("/bottle.yml");
      const QFileInfo ymlInfo(ymlPath);
      if (!ymlInfo.isFile() || ymlInfo.isSymLink()) continue;
      if (ymlInfo.size() > kMaxYamlBytes) {
        result.partial = true;
        result.warnings.append(QStringLiteral("Skipped oversized bottle.yml: %1").arg(ymlPath));
        continue;
      }
      QFile f(ymlPath);
      if (!f.open(QIODevice::ReadOnly)) {
        result.partial = true;
        result.warnings.append(QStringLiteral("Could not read bottle.yml: %1").arg(ymlPath));
        continue;
      }
      const ParsedBottle parsed =
          parseBottleYaml(f.read(kMaxYamlBytes), bottleDir.fileName(), ymlPath);
      if (!parsed.ok) {
        result.warnings.append(parsed.warning);
        continue;
      }
      const QString bottlePath = QDir::cleanPath(bottleDir.canonicalFilePath());
      for (const BottleProgram& prog : parsed.programs) {
        if (totalPrograms >= kMaxPrograms) {
          result.partial = true;
          result.warnings.append(
              QStringLiteral("Stopped reading Bottles after %1 programs").arg(kMaxPrograms));
          result.roots.removeDuplicates();
          return result;
        }
        if (isBattleNetDuplicate(prog.name, prog.executable, prog.path)) continue;
        // Refuse bottle or program names starting with '-' so bottles-cli never parses them as flags.
        if (parsed.name.startsWith(QLatin1Char('-')) || prog.name.startsWith(QLatin1Char('-'))) {
          continue;
        }
        const QString gameId = boundedBottlesGameId(
            isFlatpak, parsed.name, prog.id.isEmpty() ? prog.name : prog.id);
        if (seenIds.contains(gameId)) continue;
        seenIds.insert(gameId);
        ++totalPrograms;

        QStringList args;
        if (isFlatpak) {
          args << QStringLiteral("run") << QStringLiteral("--command=bottles-cli")
               << QStringLiteral("com.usebottles.bottles");
        }
        args << QStringLiteral("run") << QStringLiteral("-b") << parsed.name
             << QStringLiteral("-p") << prog.name;

        LauncherGameRecord rec;
        rec.gameId = gameId;
        rec.title = prog.name;
        rec.subtitle = isFlatpak ? QStringLiteral("Bottles · %1 (Flatpak)").arg(parsed.name)
                                 : QStringLiteral("Bottles · %1").arg(parsed.name);
        rec.path = !prog.folder.isEmpty() ? prog.folder : bottlePath;
        rec.executable = exe;
        rec.arguments = args;
        rec.directory = bottlePath;
        rec.flatpak = isFlatpak;
        if (!prog.path.isEmpty() && prog.path.startsWith(QLatin1Char('/'))) {
          rec.matchExecutables.append(QDir::cleanPath(prog.path));
        }
        result.games.append(std::move(rec));
      }
    }
  }
  result.roots.removeDuplicates();
  return result;
}
