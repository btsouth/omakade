#include "sources/ppsspp/PpssppScanner.h"

#include "sources/FlatpakInstall.h"
#include "sources/SonyDiscFormat.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QtEndian>

namespace {
constexpr qint64 kMaximumIniBytes = 4 * 1024 * 1024;

QString regionForId(const QString& id) {
  if (id.size() < 3) {
    return {};
  }
  if (id.startsWith(QStringLiteral("NPH"), Qt::CaseInsensitive)) {
    return QStringLiteral("Hong Kong");
  }
  if (id.startsWith(QStringLiteral("NPI"), Qt::CaseInsensitive)) {
    return QStringLiteral("Internal");
  }
  switch (id.at(2).toUpper().unicode()) {
  case 'E':
    return QStringLiteral("Europe");
  case 'U':
    return QStringLiteral("USA");
  case 'J':
    return QStringLiteral("Japan");
  case 'K':
    return QStringLiteral("Korea");
  case 'A':
    return QStringLiteral("Asia");
  default:
    return {};
  }
}

PspParamSfo parseParamSfo(const QByteArray& bytes) {
  PspParamSfo result;
  if (!SonyDiscFormat::parseParamSfo(bytes, [&](const QString& key, const QString& value) {
        if (key == QStringLiteral("TITLE")) {
          result.title = value;
        } else if (key == QStringLiteral("DISC_ID")) {
          result.discId = value.toUpper();
        } else if (key == QStringLiteral("DISC_VERSION")) {
          result.discVersion = value;
        }
      })) {
    return {};
  }
  result.title = result.title.trimmed();
  result.discId = result.discId.trimmed().toUpper();
  result.discVersion = result.discVersion.trimmed();
  result.region = regionForId(result.discId);
  return result;
}

QString gameIdForPath(const QString& path) {
  const QByteArray hash = QCryptographicHash::hash(QFileInfo(path).canonicalFilePath().toUtf8(),
                                                   QCryptographicHash::Sha256);
  return QStringLiteral("path:") + QString::fromLatin1(hash.toHex().left(24));
}

void addGame(const QString& path, bool flatpak, QSet<QString>* seenPaths, QSet<QString>* seenIds,
             PspScanResult* result) {
  const QFileInfo info(path);
  if (!info.isFile()) {
    return;
  }
  const QString extension = info.suffix().toLower();
  if (extension != QStringLiteral("iso") && extension != QStringLiteral("cso") &&
      extension != QStringLiteral("chd") && extension != QStringLiteral("pbp") &&
      extension != QStringLiteral("elf")) {
    return;
  }
  PspParamSfo sfo;
  if (extension == QStringLiteral("iso")) {
    sfo = PpssppScanner::readParamSfoFromIso(info.absoluteFilePath());
  } else if (extension == QStringLiteral("pbp")) {
    sfo = PpssppScanner::readParamSfoFromPbp(info.absoluteFilePath());
  }
  if ((extension == QStringLiteral("cso") || extension == QStringLiteral("chd")) &&
      !sfo.valid()) {
    result->warnings.append(
        QStringLiteral("Compressed PSP image has no readable PARAM.SFO: %1")
            .arg(info.absoluteFilePath()));
    return;
  }
  QString gameId = sfo.discId;
  if (gameId.isEmpty() && (sfo.valid() || extension == QStringLiteral("elf"))) {
    gameId = gameIdForPath(info.absoluteFilePath());
  } else if (gameId.isEmpty()) {
    result->warnings.append(
        QStringLiteral("PSP image has no DISC_ID and is not an ELF: %1")
            .arg(info.absoluteFilePath()));
    return;
  }
  const QString cleaned = QDir::cleanPath(info.absoluteFilePath());
  if (seenPaths->contains(cleaned) || seenIds->contains(gameId)) {
    return;
  }
  QString title = sfo.title;
  if (title.isEmpty()) {
    title = info.completeBaseName();
  }
  result->games.append(PspGameRecord{.gameId = gameId,
                                     .title = title,
                                     .path = cleaned,
                                     .discId = sfo.discId,
                                     .discVersion = sfo.discVersion,
                                     .region = sfo.region,
                                     .coverPath = {},
                                     .homebrew = sfo.discId.isEmpty(),
                                     .flatpak = flatpak});
  seenPaths->insert(cleaned);
  seenIds->insert(gameId);
}

QStringList iniPaths(const QString& configRoot) {
  bool okay = false;
  const QByteArray bytes =
      SonyDiscFormat::boundedReadFile(configRoot + QStringLiteral("/PSP/SYSTEM/ppsspp.ini"), kMaximumIniBytes, &okay);
  if (!okay) {
    return {};
  }
  QStringList paths;
  static const QRegularExpression recent(
      QStringLiteral("(?m)^\\s*FileName\\d+\\s*=\\s*(.+?)\\s*$"));
  static const QRegularExpression pinned(
      QStringLiteral("(?m)^\\s*Path\\d+\\s*=\\s*(.+?)\\s*$"));
  for (const QRegularExpression& expression : {recent, pinned}) {
    auto matches = expression.globalMatch(QString::fromUtf8(bytes));
    while (matches.hasNext()) {
      QString path = matches.next().captured(1).trimmed();
      if (path.size() >= 2 && path.startsWith(QLatin1Char('"')) &&
          path.endsWith(QLatin1Char('"'))) {
        path = path.mid(1, path.size() - 2);
      }
      if (QFileInfo::exists(path)) {
        paths.append(QDir::cleanPath(path));
      }
    }
  }
  paths.removeDuplicates();
  return paths;
}

void scanTree(const QString& root, bool flatpak, int depth, int* visited,
              QSet<QString>* seenPaths, QSet<QString>* seenIds, PspScanResult* result) {
  if (depth > 4 || *visited > 20000) {
    if (*visited > 20000) {
      result->incomplete = true;
    }
    return;
  }
  for (const QFileInfo& child :
       QDir(root).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    ++*visited;
    if (child.isFile()) {
      addGame(child.absoluteFilePath(), flatpak, seenPaths, seenIds, result);
    } else if (child.isDir()) {
      scanTree(child.absoluteFilePath(), flatpak, depth + 1, visited, seenPaths, seenIds, result);
    }
  }
}

void scanRoot(const QString& root, bool flatpak, QSet<QString>* seenPaths,
              QSet<QString>* seenIds, PspScanResult* result) {
  const QFileInfo info(root);
  if (!info.isDir()) {
    return;
  }
  result->roots.append(root);
  addGame(root, flatpak, seenPaths, seenIds, result);
  int visited = 0;
  scanTree(root, flatpak, 0, &visited, seenPaths, seenIds, result);
}
} // namespace

PspParamSfo PpssppScanner::readParamSfo(const QString& path) {
  if (path.isEmpty()) {
    return {};
  }
  bool okay = false;
  const QByteArray bytes =
      SonyDiscFormat::boundedReadFile(path, SonyDiscFormat::kMaximumSfoBytes, &okay);
  return okay ? parseParamSfo(bytes) : PspParamSfo{};
}

PspParamSfo PpssppScanner::readParamSfoFromIso(const QString& path) {
  const QByteArray bytes =
      SonyDiscFormat::readIsoEntry(path, QStringLiteral("PSP_GAME"), QStringLiteral("PARAM.SFO"));
  return bytes.isEmpty() ? PspParamSfo{} : parseParamSfo(bytes);
}

PspParamSfo PpssppScanner::readParamSfoFromPbp(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() < 40) {
    return {};
  }
  const QByteArray header = file.read(40);
  if (!header.startsWith(QByteArrayLiteral("\x00PBP"))) {
    return {};
  }
  QVector<quint32> offsets;
  for (int index = 0; index < 8; ++index) {
    offsets.append(qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar*>(header.constData() + 8 + index * 4)));
  }
  if (offsets.size() < 2 || offsets.at(0) < 40 || offsets.at(1) <= offsets.at(0) ||
      offsets.at(1) > file.size() ||
      offsets.at(1) - offsets.at(0) > SonyDiscFormat::kMaximumSfoBytes ||
      !file.seek(offsets.at(0))) {
    return {};
  }
  const QByteArray bytes = file.read(offsets.at(1) - offsets.at(0));
  return bytes.size() == static_cast<int>(offsets.at(1) - offsets.at(0))
             ? parseParamSfo(bytes)
             : PspParamSfo{};
}

QStringList PpssppScanner::discoverRoots() {
  const QString config =
      QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
      QStringLiteral("/ppsspp");
  return {config, QDir::homePath() +
                      QStringLiteral("/.var/app/org.ppsspp.PPSSPP/config/ppsspp")};
}

bool PpssppScanner::ppssppInstalled() {
  for (const QString& binary :
       {QStringLiteral("PPSSPPSDL"), QStringLiteral("ppsspp"), QStringLiteral("PPSSPP"),
        QStringLiteral("ppsspp-qt")}) {
    if (!QStandardPaths::findExecutable(binary).isEmpty()) {
      return true;
    }
  }
  return flatpakAppInstalled(QStringLiteral("org.ppsspp.PPSSPP"));
}

PspScanResult PpssppScanner::scan(const QStringList& configRoots,
                                  const QStringList& userRoots) {
  PspScanResult result;
  QSet<QString> seenPaths;
  QSet<QString> seenIds;
  for (const QString& rawRoot : configRoots) {
    const QString root = QDir::cleanPath(rawRoot);
    if (!QFileInfo(root).isDir()) {
      continue;
    }
    const bool flatpak = root.contains(QStringLiteral("/.var/app/org.ppsspp.PPSSPP/"));
    const QStringList remembered = iniPaths(root);
    for (const QString& path : remembered) {
      if (QFileInfo(path).isDir()) {
        scanRoot(path, flatpak, &seenPaths, &seenIds, &result);
      } else {
        addGame(path, flatpak, &seenPaths, &seenIds, &result);
      }
    }
    if (!remembered.isEmpty()) {
      result.roots.append(root);
    }
  }
  for (const QString& rawRoot : userRoots) {
    const QString root = QDir::cleanPath(rawRoot);
    if (!QFileInfo(root).isDir()) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("PSP folder is unavailable: %1").arg(rawRoot));
      continue;
    }
    scanRoot(root, false, &seenPaths, &seenIds, &result);
  }
  result.roots.removeDuplicates();
  return result;
}
