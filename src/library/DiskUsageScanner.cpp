#include "library/DiskUsageScanner.h"

#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <dirent.h>
#include <sys/stat.h>

namespace {

using DevIno = QPair<quint64, quint64>;

QString normalizedNoSlash(QString path) {
  path = QDir::cleanPath(path);
  while (path.size() > 1 && path.endsWith(QLatin1Char('/'))) {
    path.chop(1);
  }
  return path;
}

qint64 pathStampMsec(const QString& path) {
  if (path.isEmpty()) return 0;
  const QFileInfo info(path);
  if (!info.exists()) return 0;
  return info.lastModified().toMSecsSinceEpoch();
}

// Sums a .cue or .m3u sheet plus any referenced files living in the same directory.
qint64 measureSheetFile(const QFileInfo& sheetInfo, const QSet<QString>& allowedExts) {
  const QString ext = sheetInfo.suffix().toLower();
  if (!allowedExts.contains(ext)) return -1;
  QFile file(sheetInfo.absoluteFilePath());
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text) || file.size() > 512 * 1024) {
    return sheetInfo.size();
  }
  const QDir baseDir = sheetInfo.absoluteDir();
  const QString baseCanonical = baseDir.canonicalPath();
  if (baseCanonical.isEmpty()) return sheetInfo.size();

  QSet<QString> seen;
  qint64 total = sheetInfo.size();
  seen.insert(sheetInfo.canonicalFilePath());

  const QRegularExpression cueFileRe(
      QStringLiteral("^\\s*FILE\\s+(?:\"([^\"]+)\"|(\\S+))"),
      QRegularExpression::CaseInsensitiveOption);
  const QString text = QString::fromUtf8(file.read(512 * 1024));
  for (const QString& rawLine : text.split(QLatin1Char('\n'))) {
    const QString line = rawLine.trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
    QString ref;
    if (ext == QStringLiteral("cue")) {
      const auto match = cueFileRe.match(line);
      if (!match.hasMatch()) continue;
      ref = !match.captured(1).isEmpty() ? match.captured(1) : match.captured(2);
    } else {
      ref = line;
    }
    if (ref.isEmpty() || ref.contains(QStringLiteral("..")) || ref.startsWith(QLatin1Char('/'))) {
      continue;
    }
    const QFileInfo target(baseDir.filePath(ref));
    if (!target.exists() || !target.isFile() || target.isSymLink()) continue;
    const QString canonical = target.canonicalFilePath();
    if (canonical.isEmpty() || !canonical.startsWith(baseCanonical + QLatin1Char('/'))) continue;
    if (seen.contains(canonical)) continue;
    seen.insert(canonical);
    total += target.size();
  }
  return total;
}

} // namespace

DiskUsageScanner::DiskUsageScanner(QObject* parent) : QObject(parent) {
  connect(&m_watcher, &QFutureWatcher<BatchResult>::finished, this, [this] {
    m_running = false;
    const BatchResult result = m_watcher.result();
    if (result.generation == m_generation) {
      QStringList updated;
      updated.reserve(result.entries.size());
      for (const auto& [key, entry] : result.entries) {
        m_cache.insert(key, entry);
        updated.append(key);
      }
      for (const Request& req : result.remaining) {
        if (!m_pending.contains(req.key)) {
          m_pending.insert(req.key, req);
        }
      }
      if (!updated.isEmpty()) {
        ++m_revision;
        emit sizesUpdated(updated);
        emit changed();
      }
    }
    startNextBatch();
  });
}

DiskUsageScanner::~DiskUsageScanner() {
  ++m_generation;
  if (m_watcher.isRunning()) {
    m_watcher.waitForFinished();
  }
}

bool DiskUsageScanner::isSafeMeasureRoot(const QString& path) {
  if (path.isEmpty()) return false;
  const QFileInfo info(path);
  if (!info.isAbsolute() || info.isSymLink()) return false;
  const QString clean = normalizedNoSlash(info.canonicalFilePath());
  if (clean.isEmpty() || clean == QStringLiteral("/")) return false;

  const QString home = normalizedNoSlash(QDir::homePath());
  if (clean == home) return false;

  static const QStringList kRefusedExact{
      QStringLiteral("/home"),      QStringLiteral("/usr"),   QStringLiteral("/var"),
      QStringLiteral("/opt"),       QStringLiteral("/etc"),   QStringLiteral("/mnt"),
      QStringLiteral("/media"),     QStringLiteral("/run"),   QStringLiteral("/run/media"),
      QStringLiteral("/tmp"),       QStringLiteral("/proc"),  QStringLiteral("/sys"),
      QStringLiteral("/dev"),       QStringLiteral("/bin"),   QStringLiteral("/sbin"),
      QStringLiteral("/lib"),       QStringLiteral("/lib64"), QStringLiteral("/root"),
  };
  if (kRefusedExact.contains(clean)) return false;

  // Refuse direct mount points like /run/media/<user> or /mnt/<drive> without a game subdir,
  // and refuse broad XDG roots directly.
  if (clean == normalizedNoSlash(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)) ||
      clean == normalizedNoSlash(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)) ||
      clean == normalizedNoSlash(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.local")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.local/bin")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.local/opt")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.local/share")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.local/state")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/bin")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/Applications")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/AppImages")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.config")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.var")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/.var/app")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/Games")) ||
      clean == normalizedNoSlash(home + QStringLiteral("/ROMs"))) {
    return false;
  }

  for (const QString& prefix : {QStringLiteral("/proc/"), QStringLiteral("/sys/"),
                                QStringLiteral("/dev/"), QStringLiteral("/usr/bin"),
                                QStringLiteral("/usr/lib"), QStringLiteral("/bin/")}) {
    if (clean.startsWith(prefix)) return false;
  }
  return true;
}

qint64 DiskUsageScanner::steamSizeOnDisk(const QString& appId, const QString& installPath) {
  static const QRegularExpression kDigits(QStringLiteral("^[0-9]+$"));
  if (!kDigits.match(appId).hasMatch() || installPath.isEmpty()) return -1;

  // Typical layout: <library>/steamapps/common/<GameDir>
  QDir dir(installPath);
  QString manifestPath;
  for (int up = 0; up < 4; ++up) {
    const QString candidate =
        dir.filePath(QStringLiteral("appmanifest_%1.acf").arg(appId));
    if (QFileInfo::exists(candidate)) {
      manifestPath = candidate;
      break;
    }
    const QString inSteamapps =
        dir.filePath(QStringLiteral("steamapps/appmanifest_%1.acf").arg(appId));
    if (QFileInfo::exists(inSteamapps)) {
      manifestPath = inSteamapps;
      break;
    }
    if (!dir.cdUp()) break;
  }
  if (manifestPath.isEmpty()) return -1;

  const QFileInfo info(manifestPath);
  if (!info.isFile() || info.isSymLink() || info.size() <= 0 || info.size() > 2 * 1024 * 1024) {
    return -1;
  }
  QFile file(manifestPath);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return -1;
  const QString content = QString::fromUtf8(file.read(2 * 1024 * 1024));
  static const QRegularExpression kSizeRe(QStringLiteral("\"SizeOnDisk\"\\s+\"([0-9]+)\""));
  const auto match = kSizeRe.match(content);
  if (!match.hasMatch()) return -1;
  bool ok = false;
  const qint64 bytes = match.captured(1).toLongLong(&ok);
  return (ok && bytes >= 0) ? bytes : -1;
}

DiskUsageScanner::Measurement DiskUsageScanner::measureEntry(const Request& request) {
  return measureEntry(request, Limits{});
}

DiskUsageScanner::Measurement DiskUsageScanner::measureEntry(const Request& request,
                                                             const Limits& limits) {
  Measurement out;
  const QString candidate =
      !request.installPath.isEmpty() ? request.installPath : request.launchTarget;
  if (candidate.isEmpty()) return out;

  if (request.source == QStringLiteral("Steam") && !request.appId.isEmpty()) {
    const qint64 acfBytes = steamSizeOnDisk(request.appId, candidate);
    if (acfBytes >= 0) {
      out.bytes = acfBytes;
      out.stampMsec = pathStampMsec(candidate);
      return out;
    }
  }

  const QFileInfo info(candidate);
  if (!info.exists()) return out;
  out.stampMsec = info.lastModified().toMSecsSinceEpoch();

  if (info.isSymLink()) {
    // Allow a symlinked single ROM/file only if it points to a regular file; never walk symlink dirs.
    const QFileInfo target(info.canonicalFilePath());
    if (target.isFile()) {
      out.bytes = target.size();
      return out;
    }
    out.refused = true;
    return out;
  }

  if (info.isFile()) {
    static const QSet<QString> kSheetExts{QStringLiteral("cue"), QStringLiteral("m3u")};
    const qint64 sheetBytes = measureSheetFile(info, kSheetExts);
    out.bytes = sheetBytes >= 0 ? sheetBytes : info.size();
    return out;
  }

  if (!info.isDir()) return out;
  if (!isSafeMeasureRoot(candidate)) {
    out.refused = true;
    return out;
  }

  const QString rootCanonical = normalizedNoSlash(info.canonicalFilePath());
  struct Frame {
    QByteArray path;
    int depth = 0;
  };
  QVector<Frame> stack;
  stack.append({QFile::encodeName(rootCanonical), 0});

  QSet<DevIno> visitedDirs;
  QSet<DevIno> countedHardlinks;
  struct stat rootSt{};
  if (::lstat(stack.first().path.constData(), &rootSt) != 0 || !S_ISDIR(rootSt.st_mode)) {
    return out;
  }
  visitedDirs.insert({static_cast<quint64>(rootSt.st_dev), static_cast<quint64>(rootSt.st_ino)});

  QElapsedTimer timer;
  timer.start();
  qint64 totalBytes = 0;
  int seenFiles = 0;

  while (!stack.isEmpty()) {
    if ((seenFiles & 255) == 0 && timer.elapsed() > limits.perGameBudgetMs) {
      out.bytes = -1;
      out.timedOut = true;
      return out;
    }
    const Frame frame = stack.takeLast();
    DIR* dir = ::opendir(frame.path.constData());
    if (!dir) continue;

    while (const dirent* entry = ::readdir(dir)) {
      const char* name = entry->d_name;
      if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
        continue;
      }
      if (++seenFiles > limits.maxFilesPerGame) {
        ::closedir(dir);
        out.bytes = -1;
        out.timedOut = true;
        return out;
      }
      if ((seenFiles & 255) == 0 && timer.elapsed() > limits.perGameBudgetMs) {
        ::closedir(dir);
        out.bytes = -1;
        out.timedOut = true;
        return out;
      }
      QByteArray child = frame.path;
      child.append('/');
      child.append(name);
      struct stat st{};
      if (::lstat(child.constData(), &st) != 0) continue;
      if (S_ISLNK(st.st_mode)) continue;

      if (S_ISDIR(st.st_mode)) {
        if (frame.depth >= limits.maxDepth) {
          ::closedir(dir);
          out.bytes = -1;
          out.timedOut = true;
          return out;
        }
        const DevIno key{static_cast<quint64>(st.st_dev), static_cast<quint64>(st.st_ino)};
        if (!visitedDirs.contains(key)) {
          visitedDirs.insert(key);
          stack.append({child, frame.depth + 1});
        }
      } else if (S_ISREG(st.st_mode)) {
        if (st.st_nlink > 1) {
          const DevIno key{static_cast<quint64>(st.st_dev), static_cast<quint64>(st.st_ino)};
          if (countedHardlinks.contains(key)) continue;
          countedHardlinks.insert(key);
        }
        if (st.st_size > 0) {
          totalBytes += static_cast<qint64>(st.st_size);
        }
      }
    }
    ::closedir(dir);
  }

  out.bytes = totalBytes;
  return out;
}

QString DiskUsageScanner::formatSize(qint64 bytes) {
  if (bytes < 0) return {};
  constexpr qint64 kMiB = 1024LL * 1024LL;
  constexpr qint64 kGiB = kMiB * 1024LL;
  constexpr qint64 kTiB = kGiB * 1024LL;
  if (bytes < kMiB) return QStringLiteral("< 1 MB");
  if (bytes < kGiB) {
    return QStringLiteral("%1 MB").arg(qMax<qint64>(1, (bytes + kMiB / 2) / kMiB));
  }
  if (bytes < kTiB) {
    const double gb = static_cast<double>(bytes) / static_cast<double>(kGiB);
    return QStringLiteral("%1 GB").arg(gb, 0, 'f', gb >= 100.0 ? 0 : 1);
  }
  const double tb = static_cast<double>(bytes) / static_cast<double>(kTiB);
  return QStringLiteral("%1 TB").arg(tb, 0, 'f', 2);
}

QString DiskUsageScanner::folderTargetFor(const QString& path) {
  if (path.isEmpty()) return {};
  const QFileInfo info(path);
  if (!info.isAbsolute() || !info.exists()) return {};
  if (info.isDir()) return info.canonicalFilePath();
  if (info.isFile()) return info.dir().canonicalPath();
  return {};
}

bool DiskUsageScanner::openInstallFolder(const QString& path) const {
  const QString target = folderTargetFor(path);
  if (target.isEmpty()) return false;
  return QDesktopServices::openUrl(QUrl::fromLocalFile(target));
}

qint64 DiskUsageScanner::bytesFor(const QString& key) const {
  const auto it = m_cache.constFind(key);
  return it != m_cache.constEnd() ? it->bytes : -1;
}

bool DiskUsageScanner::hasMeasurement(const QString& key) const {
  return m_cache.contains(key);
}

void DiskUsageScanner::request(const QVector<Request>& requests) {
  for (const Request& req : requests) {
    if (req.key.isEmpty()) continue;
    const QString path = !req.installPath.isEmpty() ? req.installPath : req.launchTarget;
    if (path.isEmpty()) continue;
    const auto cached = m_cache.constFind(req.key);
    if (cached != m_cache.constEnd() && cached->path == path) {
      const qint64 currentStamp = pathStampMsec(path);
      if (currentStamp == cached->stampMsec) continue;
    }
    m_pending.insert(req.key, req);
  }
  startNextBatch();
}

void DiskUsageScanner::invalidate() {
  ++m_generation;
  m_cache.clear();
  m_pending.clear();
  ++m_revision;
  emit changed();
}

void DiskUsageScanner::invalidateKey(const QString& key) {
  const bool removedCache = m_cache.remove(key) > 0;
  m_pending.remove(key);
  if (removedCache) {
    ++m_revision;
    emit sizesUpdated({key});
    emit changed();
  }
}

void DiskUsageScanner::invalidateUnderPath(const QString& path) {
  const QString clean = normalizedNoSlash(path);
  if (clean.isEmpty()) return;
  QStringList removed;
  for (auto it = m_cache.begin(); it != m_cache.end();) {
    const QString entryPath = normalizedNoSlash(it->path);
    if (entryPath == clean || entryPath.startsWith(clean + QLatin1Char('/'))) {
      removed.append(it.key());
      it = m_cache.erase(it);
    } else {
      ++it;
    }
  }
  for (const QString& key : removed) m_pending.remove(key);
  if (!removed.isEmpty()) {
    ++m_revision;
    emit sizesUpdated(removed);
    emit changed();
  }
}

void DiskUsageScanner::startNextBatch() {
  if (m_running || m_pending.isEmpty()) return;
  constexpr int kMaxBatchSize = 64;
  QVector<Request> batch;
  batch.reserve(qMin(kMaxBatchSize, m_pending.size()));
  for (auto it = m_pending.begin(); it != m_pending.end() && batch.size() < kMaxBatchSize;) {
    batch.append(it.value());
    it = m_pending.erase(it);
  }
  if (batch.isEmpty()) return;

  m_running = true;
  const quint64 generation = m_generation;
  m_watcher.setFuture(QtConcurrent::run([batch, generation] {
    BatchResult result;
    result.generation = generation;
    result.entries.reserve(batch.size());
    Limits limits;
    QElapsedTimer passTimer;
    passTimer.start();
    for (qsizetype i = 0; i < batch.size(); ++i) {
      if (passTimer.elapsed() > limits.totalPassBudgetMs) {
        for (qsizetype j = i; j < batch.size(); ++j) {
          result.remaining.append(batch.at(j));
        }
        break;
      }
      const Request& req = batch.at(i);
      const Measurement m = measureEntry(req, limits);
      const QString path = !req.installPath.isEmpty() ? req.installPath : req.launchTarget;
      result.entries.append({req.key, CacheEntry{m.bytes, m.stampMsec, path}});
    }
    return result;
  }));
}
