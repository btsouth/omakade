#include "saves/SaveSync.h"

#include "saves/SaveSetStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <unistd.h>

namespace SaveSync {
namespace {

constexpr int kManifestFormat = 1;
constexpr int kStateFormat = 1;
constexpr qint64 kMaxFileBytes = 256LL * 1024 * 1024;
constexpr qint64 kMaxTotalBytes = 512LL * 1024 * 1024;
constexpr int kMaxFilesPerGame = 4096;
constexpr qint64 kRomHeadBytes = 16LL * 1024 * 1024;
constexpr qint64 kRomTailBytes = 64LL * 1024;

QString sha256Bytes(const QByteArray& bytes) {
  return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString sanitizeSlug(const QString& raw, int maxLen = 48) {
  QString out;
  out.reserve(qMin(raw.size(), maxLen));
  for (const QChar c : raw.toLower()) {
    if ((c >= QLatin1Char('a') && c <= QLatin1Char('z')) ||
        (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('-') ||
        c == QLatin1Char('_')) {
      out.append(c);
    } else if (!out.isEmpty() && !out.endsWith(QLatin1Char('-'))) {
      out.append(QLatin1Char('-'));
    }
    if (out.size() >= maxLen) break;
  }
  while (out.endsWith(QLatin1Char('-'))) out.chop(1);
  return out;
}

bool validRoleName(const QString& role) {
  static const QRegularExpression kRoleRe(QStringLiteral("^[A-Za-z0-9._-]{1,96}$"));
  return kRoleRe.match(role).hasMatch() && role != QStringLiteral(".") &&
         role != QStringLiteral("..");
}

bool validRelPath(const QString& rel) {
  if (rel.isEmpty() || rel.size() > 512 || rel.contains(QChar::Null) ||
      rel.startsWith(QLatin1Char('/')) || rel.contains(QLatin1Char('\\'))) {
    return false;
  }
  const QStringList parts = rel.split(QLatin1Char('/'));
  for (const QString& p : parts) {
    if (p.isEmpty() || p == QStringLiteral(".") || p == QStringLiteral("..")) return false;
  }
  return true;
}

bool validPortableId(const QString& id) {
  static const QRegularExpression kIdRe(QStringLiteral("^[a-z0-9][a-z0-9._:-]{1,127}$"));
  return kIdRe.match(id).hasMatch() && !id.contains(QStringLiteral(".."));
}

// Ensures neither path nor any existing ancestor component is a symlink.
bool noSymlinkComponents(QString path) {
  if (path.isEmpty() || !QFileInfo(path).isAbsolute()) return false;
  path = QDir::cleanPath(path);
  while (!path.isEmpty()) {
    const QFileInfo info(path);
    if (info.isSymLink()) return false;
    const QString parent = info.absolutePath();
    if (parent == path) break;
    path = parent;
  }
  return true;
}

bool writeFileAtomic(const QString& path, const QByteArray& bytes, bool privatePerms = false) {
  if (!noSymlinkComponents(path)) return false;
  const QFileInfo info(path);
  if (!QDir().mkpath(info.absolutePath())) return false;
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return false;
  if (privatePerms) {
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
  }
  if (file.write(bytes) != bytes.size()) {
    file.cancelWriting();
    return false;
  }
  if (!file.flush()) {
    file.cancelWriting();
    return false;
  }
  ::fsync(file.handle());
  return file.commit();
}

struct CollectedFile {
  QString role;
  QString relPath;
  QString absolutePath;
  QString sha256;
  qint64 size = 0;
};

bool matchesTreeFilter(const RoleTarget& target, const QString& relPath, const QString& fileName) {
  if (!target.patterns.isEmpty()) {
    bool matched = false;
    for (const QString& pattern : target.patterns) {
      const QRegularExpression re = QRegularExpression::fromWildcard(pattern, Qt::CaseInsensitive);
      if (re.match(fileName).hasMatch()) {
        matched = true;
        break;
      }
    }
    if (!matched) return false;
  }
  if (!target.relativePattern.isEmpty()) {
    const QRegularExpression re(target.relativePattern);
    if (!re.match(relPath).hasMatch()) return false;
  }
  return true;
}

bool collectLocalFiles(const QVector<RoleTarget>& targets, QVector<CollectedFile>* out,
                       QString* error) {
  out->clear();
  qint64 totalBytes = 0;
  QSet<QString> seenRolePaths;
  for (const RoleTarget& target : targets) {
    if (!validRoleName(target.role) || target.localPath.isEmpty()) {
      if (error) *error = QStringLiteral("Invalid save sync role or local path.");
      return false;
    }
    if (!noSymlinkComponents(target.localPath)) {
      if (error) *error = QStringLiteral("Refused to sync a save path containing a symbolic link.");
      return false;
    }
    const QFileInfo info(target.localPath);
    if (!info.exists()) continue;

    if (!target.isTree) {
      if (!info.isFile() || info.isSymLink()) {
        if (error) *error = QStringLiteral("Save target is not a regular file.");
        return false;
      }
      if (info.size() > kMaxFileBytes || totalBytes + info.size() > kMaxTotalBytes) {
        if (error) *error = QStringLiteral("Save file exceeds sync size limit.");
        return false;
      }
      QFile file(target.localPath);
      if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Could not read local save file.");
        return false;
      }
      QCryptographicHash hasher(QCryptographicHash::Sha256);
      if (!hasher.addData(&file)) {
        if (error) *error = QStringLiteral("Could not hash local save file.");
        return false;
      }
      // Single-file roles are uniquely named by `target.role`, so use a filename-independent
      // relative key ("data") to allow different ROM/save filenames across machines.
      const QString rel = QStringLiteral("data");
      const QString key = target.role + QLatin1Char('/') + rel;
      if (seenRolePaths.contains(key)) continue;
      seenRolePaths.insert(key);
      totalBytes += info.size();
      out->append({target.role, rel, target.localPath,
                   QString::fromLatin1(hasher.result().toHex()), info.size()});
    } else {
      if (!info.isDir() || info.isSymLink()) {
        if (error) *error = QStringLiteral("Save tree target is not a regular directory.");
        return false;
      }
      const QDir rootDir(target.localPath);
      QDirIterator it(target.localPath, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot |
                                            QDir::Hidden,
                      QDirIterator::Subdirectories);
      while (it.hasNext()) {
        const QString entryPath = it.next();
        const QFileInfo fi(entryPath);
        if (fi.isSymLink()) {
          if (error) *error = QStringLiteral("Refused to sync a save tree containing a symbolic link.");
          return false;
        }
        if (!fi.isFile()) continue;
        const QString rel = rootDir.relativeFilePath(entryPath);
        if (!validRelPath(rel)) continue;
        if (!matchesTreeFilter(target, rel, fi.fileName())) continue;
        if (out->size() >= kMaxFilesPerGame) {
          if (error) *error = QStringLiteral("Save tree exceeds maximum file count for sync.");
          return false;
        }
        if (fi.size() > kMaxFileBytes || totalBytes + fi.size() > kMaxTotalBytes) {
          if (error) *error = QStringLiteral("Save tree exceeds sync size limit.");
          return false;
        }
        QFile file(entryPath);
        if (!file.open(QIODevice::ReadOnly)) {
          if (error) *error = QStringLiteral("Could not read local save tree file.");
          return false;
        }
        QCryptographicHash hasher(QCryptographicHash::Sha256);
        if (!hasher.addData(&file)) {
          if (error) *error = QStringLiteral("Could not hash local save tree file.");
          return false;
        }
        const QString key = target.role + QLatin1Char('/') + rel;
        if (seenRolePaths.contains(key)) continue;
        seenRolePaths.insert(key);
        totalBytes += fi.size();
        out->append({target.role, rel, entryPath,
                     QString::fromLatin1(hasher.result().toHex()), fi.size()});
      }
    }
  }
  std::sort(out->begin(), out->end(), [](const CollectedFile& a, const CollectedFile& b) {
    if (a.role != b.role) return a.role < b.role;
    return a.relPath < b.relPath;
  });
  return true;
}

QString combinedHashForEntries(const QVector<CollectedFile>& files) {
  if (files.isEmpty()) return {};
  QCryptographicHash hasher(QCryptographicHash::Sha256);
  for (const CollectedFile& f : files) {
    hasher.addData(f.role.toUtf8());
    hasher.addData(QByteArrayView("\0", 1));
    hasher.addData(f.relPath.toUtf8());
    hasher.addData(QByteArrayView("\0", 1));
    hasher.addData(f.sha256.toLatin1());
    hasher.addData(QByteArrayView("\n", 1));
  }
  return QString::fromLatin1(hasher.result().toHex());
}

QString stateFilePath(const QString& stateDir) {
  return QDir::cleanPath(stateDir) + QStringLiteral("/save-sync-state.json");
}

QString pendingFilePath(const QString& stateDir) {
  return QDir::cleanPath(stateDir) + QStringLiteral("/save-sync-pending.json");
}

QJsonObject readStateObject(const QString& stateDir, bool* ok) {
  const QString path = stateFilePath(stateDir);
  QFile file(path);
  if (!file.exists()) {
    *ok = true;
    return QJsonObject{{QStringLiteral("format"), kStateFormat},
                       {QStringLiteral("games"), QJsonObject{}}};
  }
  if (!noSymlinkComponents(path) || file.size() > 8 * 1024 * 1024 ||
      !file.open(QIODevice::ReadOnly)) {
    *ok = false;
    return {};
  }
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject() || doc.object().value(QStringLiteral("format")).toInt() != kStateFormat ||
      !doc.object().value(QStringLiteral("games")).isObject()) {
    *ok = false;
    return {};
  }
  *ok = true;
  return doc.object();
}

bool writeStateObject(const QString& stateDir, const QJsonObject& state) {
  return writeFileAtomic(stateFilePath(stateDir),
                         QJsonDocument(state).toJson(QJsonDocument::Indented), true);
}

QString remoteGameDir(const QString& syncRoot, const QString& portableId) {
  // Replace ':' with '_' in directory name for cross-filesystem (exFAT/NTFS/SMB) portability.
  QString safeDir = portableId;
  safeDir.replace(QLatin1Char(':'), QLatin1Char('_'));
  return QDir::cleanPath(syncRoot) + QStringLiteral("/games/") + safeDir;
}

bool publishRemoteSnapshot(const QString& syncRoot, const QString& portableId,
                           const QString& title, const QString& machineId,
                           const QVector<CollectedFile>& files, const QString& contentHash,
                           QString* snapshotIdOut, QString* error) {
  const QString gameDir = remoteGameDir(syncRoot, portableId);
  const QString snapshotId =
      QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddTHHmmsszzzZ")) +
      QLatin1Char('-') + QUuid::createUuid().toString(QUuid::Id128).left(8);
  const QString snapDir = gameDir + QStringLiteral("/snapshots/") + snapshotId;
  const QString filesRoot = snapDir + QStringLiteral("/files");
  if (!noSymlinkComponents(snapDir) || !QDir().mkpath(filesRoot)) {
    if (error) *error = QStringLiteral("Could not create remote snapshot directory.");
    return false;
  }

  QJsonArray fileArray;
  for (const CollectedFile& f : files) {
    QFile src(f.absolutePath);
    if (!src.open(QIODevice::ReadOnly)) {
      if (error) *error = QStringLiteral("Could not read local save while staging snapshot.");
      return false;
    }
    const QByteArray data = src.readAll();
    if (sha256Bytes(data) != f.sha256) {
      if (error) *error = QStringLiteral("Local save changed while staging snapshot.");
      return false;
    }
    const QString dest = filesRoot + QLatin1Char('/') + f.role + QLatin1Char('/') + f.relPath;
    if (!writeFileAtomic(dest, data)) {
      if (error) *error = QStringLiteral("Could not write file to remote snapshot.");
      return false;
    }
    fileArray.append(QJsonObject{
        {QStringLiteral("role"), f.role},
        {QStringLiteral("relPath"), f.relPath},
        {QStringLiteral("sha256"), f.sha256},
        {QStringLiteral("size"), f.size},
    });
  }

  // Manifest-last atomic publication: snapshot is invisible/invalid until manifest.json commits.
  const QJsonObject manifest{
      {QStringLiteral("format"), kManifestFormat},
      {QStringLiteral("portableId"), portableId},
      {QStringLiteral("title"), title},
      {QStringLiteral("snapshotId"), snapshotId},
      {QStringLiteral("machineId"), machineId.isEmpty() ? defaultMachineId() : machineId},
      {QStringLiteral("createdAt"), QDateTime::currentSecsSinceEpoch()},
      {QStringLiteral("contentHash"), contentHash},
      {QStringLiteral("files"), fileArray},
  };
  if (!writeFileAtomic(snapDir + QStringLiteral("/manifest.json"),
                       QJsonDocument(manifest).toJson(QJsonDocument::Indented))) {
    if (error) *error = QStringLiteral("Could not publish remote snapshot manifest.");
    return false;
  }

  const QJsonObject latest{
      {QStringLiteral("format"), kManifestFormat},
      {QStringLiteral("portableId"), portableId},
      {QStringLiteral("snapshotId"), snapshotId},
      {QStringLiteral("contentHash"), contentHash},
      {QStringLiteral("updatedAt"), QDateTime::currentSecsSinceEpoch()},
  };
  if (!writeFileAtomic(gameDir + QStringLiteral("/latest.json"),
                       QJsonDocument(latest).toJson(QJsonDocument::Indented))) {
    if (error) *error = QStringLiteral("Could not update remote latest pointer.");
    return false;
  }

  *snapshotIdOut = snapshotId;
  return true;
}

enum class RemoteReadStatus { None, Valid, Incomplete };

RemoteReadStatus readRemoteLatest(const QString& syncRoot, const QString& portableId,
                                  QString* snapshotIdOut, QString* snapshotDirOut,
                                  QJsonObject* manifestOut, QString* error) {
  const QString gameDir = remoteGameDir(syncRoot, portableId);
  const QString latestPath = gameDir + QStringLiteral("/latest.json");
  if (!QFileInfo::exists(latestPath)) {
    // If snapshots exist without latest.json, treat as incomplete transfer rather than empty.
    const QDir snaps(gameDir + QStringLiteral("/snapshots"));
    if (snaps.exists() &&
        !snaps.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty()) {
      if (error) *error = QStringLiteral("Remote sync transfer is incomplete (missing latest.json).");
      return RemoteReadStatus::Incomplete;
    }
    return RemoteReadStatus::None;
  }
  if (!noSymlinkComponents(latestPath)) {
    if (error) *error = QStringLiteral("Remote latest pointer contains a symbolic link.");
    return RemoteReadStatus::Incomplete;
  }
  QFile file(latestPath);
  if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
    if (error) *error = QStringLiteral("Could not read remote latest pointer.");
    return RemoteReadStatus::Incomplete;
  }
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject()) {
    if (error) *error = QStringLiteral("Remote latest pointer is corrupt.");
    return RemoteReadStatus::Incomplete;
  }
  const QJsonObject latest = doc.object();
  const QString snapId = latest.value(QStringLiteral("snapshotId")).toString();
  static const QRegularExpression kSnapIdRe(QStringLiteral("^[A-Za-z0-9._-]{8,96}$"));
  if (latest.value(QStringLiteral("format")).toInt() != kManifestFormat ||
      !kSnapIdRe.match(snapId).hasMatch()) {
    if (error) *error = QStringLiteral("Remote latest pointer has an invalid snapshot ID.");
    return RemoteReadStatus::Incomplete;
  }
  const QString snapDir = gameDir + QStringLiteral("/snapshots/") + snapId;
  if (!verifyRemoteSnapshot(snapDir, manifestOut, error)) {
    return RemoteReadStatus::Incomplete;
  }
  if (manifestOut->value(QStringLiteral("portableId")).toString() != portableId ||
      manifestOut->value(QStringLiteral("contentHash")).toString() !=
          latest.value(QStringLiteral("contentHash")).toString()) {
    if (error) *error = QStringLiteral("Remote snapshot metadata does not match latest pointer.");
    return RemoteReadStatus::Incomplete;
  }
  *snapshotIdOut = snapId;
  *snapshotDirOut = snapDir;
  return RemoteReadStatus::Valid;
}

QString recoveryDirFor(const QString& stateDir) {
  return QDir::cleanPath(stateDir) + QStringLiteral("/save-sync-recovery");
}

bool replayRecoveryJournal(const QString& journalPath, QString* error) {
  if (!noSymlinkComponents(journalPath)) {
    if (error) *error = QStringLiteral("Save sync recovery journal path is unsafe.");
    return false;
  }
  QFile jf(journalPath);
  if (!jf.open(QIODevice::ReadOnly) || jf.size() > 16 * 1024 * 1024) {
    if (error) *error = QStringLiteral("Could not read save sync recovery journal.");
    return false;
  }
  const QJsonDocument doc = QJsonDocument::fromJson(jf.readAll());
  if (!doc.isObject()) {
    if (error) *error = QStringLiteral("Save sync recovery journal is damaged.");
    return false;
  }
  const QJsonObject obj = doc.object();
  if (obj.value(QStringLiteral("format")).toInt() != 1 ||
      !obj.value(QStringLiteral("entries")).isArray()) {
    if (error) *error = QStringLiteral("Save sync recovery journal format is unsupported.");
    return false;
  }
  bool allOk = true;
  for (const QJsonValue& val : obj.value(QStringLiteral("entries")).toArray()) {
    const QJsonObject entry = val.toObject();
    const QString localDest = entry.value(QStringLiteral("localDest")).toString();
    const bool existed = entry.value(QStringLiteral("existed")).toBool();
    if (localDest.isEmpty() || !QFileInfo(localDest).isAbsolute() || !noSymlinkComponents(localDest)) {
      allOk = false;
      continue;
    }
    if (existed) {
      const QString backupCopy = entry.value(QStringLiteral("backupCopy")).toString();
      const QString expectedSha = entry.value(QStringLiteral("originalSha256")).toString();
      if (backupCopy.isEmpty() || !noSymlinkComponents(backupCopy)) {
        allOk = false;
        continue;
      }
      QFile copy(backupCopy);
      if (!copy.open(QIODevice::ReadOnly)) {
        allOk = false;
        continue;
      }
      const QByteArray bytes = copy.readAll();
      if (sha256Bytes(bytes) != expectedSha || !writeFileAtomic(localDest, bytes)) {
        allOk = false;
      }
    } else if (QFileInfo::exists(localDest)) {
      if (!QFile::remove(localDest)) {
        allOk = false;
      }
    }
  }
  if (!allOk) {
    if (error) {
      *error = QStringLiteral(
          "Could not finish rolling back an interrupted save sync; recovery copies were kept.");
    }
    return false;
  }
  QFile::remove(journalPath);
  return true;
}

bool applyRemoteSnapshotWithRollback(const TargetSet& targets, const QString& snapshotDir,
                                     const QJsonObject& manifest, const QString& stateDir,
                                     const Options& options, bool* rolledBackOut, QString* error) {
  *rolledBackOut = false;
  QHash<QString, RoleTarget> targetByRole;
  for (const RoleTarget& t : targets.targets) {
    targetByRole.insert(t.role, t);
  }

  // Resolve and validate every destination (including tree pattern/relativePattern filters)
  // before touching a single local file.
  struct PlannedWrite {
    QString remoteSource;
    QString localDest;
    QString expectedSha256;
  };
  QVector<PlannedWrite> writes;
  QSet<QString> plannedDestPaths;
  const QJsonArray files = manifest.value(QStringLiteral("files")).toArray();
  for (const QJsonValue& val : files) {
    const QJsonObject entry = val.toObject();
    const QString role = entry.value(QStringLiteral("role")).toString();
    const QString relPath = entry.value(QStringLiteral("relPath")).toString();
    const QString sha = entry.value(QStringLiteral("sha256")).toString();
    if (!targetByRole.contains(role) || !validRelPath(relPath)) {
      if (error) *error = QStringLiteral("Remote snapshot contains a save role not mapped on this machine.");
      return false;
    }
    const RoleTarget& roleTarget = targetByRole.value(role);
    if (roleTarget.isTree &&
        !matchesTreeFilter(roleTarget, relPath, QFileInfo(relPath).fileName())) {
      if (error) {
        *error = QStringLiteral(
            "Remote snapshot contains a file excluded by this machine's save layout.");
      }
      return false;
    }
    const QString localDest =
        roleTarget.isTree ? QDir::cleanPath(roleTarget.localPath + QLatin1Char('/') + relPath)
                          : roleTarget.localPath;
    if (!noSymlinkComponents(localDest)) {
      if (error) *error = QStringLiteral("Refused to restore over a symbolic link.");
      return false;
    }
    const QString remoteSrc =
        snapshotDir + QStringLiteral("/files/") + role + QLatin1Char('/') + relPath;
    writes.append({remoteSrc, localDest, sha});
    plannedDestPaths.insert(QDir::cleanPath(localDest));
  }

  // Identify existing local files in the target set that were deleted on the remote machine
  // so pulling does not resurrect deleted save slots.
  QVector<CollectedFile> existingLocal;
  if (!collectLocalFiles(targets.targets, &existingLocal, error)) {
    return false;
  }
  QStringList removals;
  for (const CollectedFile& cur : existingLocal) {
    const QString cleanAbs = QDir::cleanPath(cur.absolutePath);
    if (!plannedDestPaths.contains(cleanAbs)) {
      removals.append(cleanAbs);
    }
  }

  // Stage a full pre-restore local backup AND persist a recovery journal before modifying
  // or deleting any live file, so a crash mid-pull rolls back cleanly on next launch/sync.
  struct BackupEntry {
    QString localDest;
    QString backupCopy;
    bool existed = false;
    QString originalSha256;
  };
  const QString slug = sanitizeSlug(targets.portableId, 64);
  const QString rollbackDir =
      QDir::cleanPath(stateDir) + QStringLiteral("/save-sync-rollback/") + slug +
      QLatin1Char('/') +
      QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddTHHmmsszzzZ")) +
      QLatin1Char('-') + QUuid::createUuid().toString(QUuid::Id128).left(6);
  const QString recoveryDir = recoveryDirFor(stateDir);
  if (!noSymlinkComponents(rollbackDir) || !QDir().mkpath(rollbackDir) ||
      !noSymlinkComponents(recoveryDir) || !QDir().mkpath(recoveryDir)) {
    if (error) *error = QStringLiteral("Could not create pre-restore rollback backup folder.");
    return false;
  }

  QStringList allTouchedPaths;
  QSet<QString> seenTouched;
  for (const PlannedWrite& w : writes) {
    const QString clean = QDir::cleanPath(w.localDest);
    if (!seenTouched.contains(clean)) {
      seenTouched.insert(clean);
      allTouchedPaths.append(clean);
    }
  }
  for (const QString& rem : removals) {
    if (!seenTouched.contains(rem)) {
      seenTouched.insert(rem);
      allTouchedPaths.append(rem);
    }
  }

  QVector<BackupEntry> backups;
  backups.reserve(allTouchedPaths.size());
  QJsonArray journalEntries;
  for (int i = 0; i < allTouchedPaths.size(); ++i) {
    const QString dest = allTouchedPaths[i];
    BackupEntry b;
    b.localDest = dest;
    const QFileInfo fi(dest);
    if (fi.exists()) {
      if (!fi.isFile() || fi.isSymLink()) {
        if (error) *error = QStringLiteral("Local save destination is not a regular file.");
        return false;
      }
      QFile existing(dest);
      if (!existing.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Could not back up local save before restore.");
        return false;
      }
      const QByteArray bytes = existing.readAll();
      b.existed = true;
      b.originalSha256 = sha256Bytes(bytes);
      b.backupCopy = rollbackDir + QStringLiteral("/file-%1.bak").arg(i);
      if (!writeFileAtomic(b.backupCopy, bytes, true)) {
        if (error) *error = QStringLiteral("Could not commit pre-restore rollback backup.");
        return false;
      }
    }
    backups.append(b);
    journalEntries.append(QJsonObject{
        {QStringLiteral("localDest"), b.localDest},
        {QStringLiteral("backupCopy"), b.backupCopy},
        {QStringLiteral("existed"), b.existed},
        {QStringLiteral("originalSha256"), b.originalSha256},
    });
  }

  const QString journalPath = recoveryDir + QLatin1Char('/') + slug + QStringLiteral(".json");
  const QJsonObject journalObj{
      {QStringLiteral("format"), 1},
      {QStringLiteral("portableId"), targets.portableId},
      {QStringLiteral("rollbackDir"), rollbackDir},
      {QStringLiteral("entries"), journalEntries},
  };
  if (!writeFileAtomic(journalPath, QJsonDocument(journalObj).toJson(QJsonDocument::Compact),
                       true)) {
    if (error) *error = QStringLiteral("Could not persist pre-restore recovery journal.");
    return false;
  }

  auto rollback = [&] {
    QString rbErr;
    *rolledBackOut = replayRecoveryJournal(journalPath, &rbErr);
  };

  for (const PlannedWrite& w : writes) {
    QFile src(w.remoteSource);
    if (!src.open(QIODevice::ReadOnly)) {
      rollback();
      if (error) *error = QStringLiteral("Could not read verified remote save file during restore.");
      return false;
    }
    const QByteArray bytes = src.readAll();
    if (sha256Bytes(bytes) != w.expectedSha256) {
      rollback();
      if (error) *error = QStringLiteral("Remote save file hash changed during restore.");
      return false;
    }
    const bool written = options.writeFile ? options.writeFile(w.localDest, bytes)
                                           : writeFileAtomic(w.localDest, bytes);
    if (!written) {
      rollback();
      if (error) *error = QStringLiteral("Could not write restored save file; local saves were rolled back.");
      return false;
    }
    QFile verify(w.localDest);
    if (!verify.open(QIODevice::ReadOnly) || sha256Bytes(verify.readAll()) != w.expectedSha256) {
      rollback();
      if (error) *error = QStringLiteral("Restored save verification failed; local saves were rolled back.");
      return false;
    }
  }

  for (const QString& rem : removals) {
    if (QFileInfo::exists(rem) && !QFile::remove(rem)) {
      rollback();
      if (error) {
        *error = QStringLiteral(
            "Could not remove deleted save file during restore; local saves were rolled back.");
      }
      return false;
    }
  }

  // Verify the complete resulting local save set matches the manifest contentHash before
  // clearing the durable recovery journal.
  QString finalHashErr;
  const QString finalHash = computeLocalHash(targets.targets, &finalHashErr);
  if (finalHash.isEmpty() || finalHash != manifest.value(QStringLiteral("contentHash")).toString()) {
    rollback();
    if (error) {
      *error = QStringLiteral(
          "Post-restore save set verification did not match snapshot; local saves were rolled back.");
    }
    return false;
  }

  QFile::remove(journalPath);
  return true;
}

QJsonObject roleTargetToJson(const RoleTarget& t) {
  return QJsonObject{
      {QStringLiteral("role"), t.role},
      {QStringLiteral("localPath"), t.localPath},
      {QStringLiteral("isTree"), t.isTree},
      {QStringLiteral("patterns"), QJsonArray::fromStringList(t.patterns)},
      {QStringLiteral("relativePattern"), t.relativePattern},
  };
}

RoleTarget roleTargetFromJson(const QJsonObject& obj) {
  RoleTarget t;
  t.role = obj.value(QStringLiteral("role")).toString();
  t.localPath = obj.value(QStringLiteral("localPath")).toString();
  t.isTree = obj.value(QStringLiteral("isTree")).toBool();
  for (const QJsonValue& v : obj.value(QStringLiteral("patterns")).toArray()) {
    if (v.isString()) t.patterns.append(v.toString());
  }
  t.relativePattern = obj.value(QStringLiteral("relativePattern")).toString();
  return t;
}

enum class SyncMode { Normal, ForceKeepLocal, ForceKeepRemote };

Result runSyncInternal(const TargetSet& targets, const QString& syncRoot, const QString& stateDir,
                       const std::function<bool()>& emulatorRunning, const Options& options,
                       SyncMode mode) {
  Result res;
  res.portableId = targets.portableId;

  if (!validPortableId(targets.portableId) || targets.targets.isEmpty()) {
    res.outcome = Outcome::InvalidTarget;
    res.message = QStringLiteral("Game does not have a portable save identity for sync.");
    return res;
  }
  if (targets.shared && !options.allowSharedContainer) {
    res.outcome = Outcome::SharedRefused;
    res.message = QStringLiteral(
        "This save file is shared across multiple games. Enable whole-container sync explicitly "
        "before syncing it.");
    return res;
  }
  if (emulatorRunning && emulatorRunning()) {
    res.outcome = Outcome::EmulatorRunning;
    res.message = QStringLiteral("Close the running game or emulator before syncing saves.");
    return res;
  }
  const QFileInfo syncRootInfo(syncRoot);
  if (syncRoot.isEmpty() || !syncRootInfo.isAbsolute() || !syncRootInfo.exists() ||
      !syncRootInfo.isDir() || !noSymlinkComponents(syncRoot)) {
    res.outcome = Outcome::SyncRootUnavailable;
    res.message = QStringLiteral("Save sync folder is unavailable or not mounted.");
    return res;
  }
  if (stateDir.isEmpty() || !noSymlinkComponents(stateDir) || !QDir().mkpath(stateDir)) {
    res.outcome = Outcome::Error;
    res.message = QStringLiteral("Save sync state folder is unavailable.");
    return res;
  }

  QLockFile lock(QDir::cleanPath(stateDir) + QStringLiteral("/save-sync.lock"));
  lock.setStaleLockTime(30000);
  if (!lock.tryLock(2000)) {
    res.outcome = Outcome::Error;
    res.message = QStringLiteral("Another save sync operation is currently running.");
    return res;
  }

  // Finish rolling back any interrupted pull from a prior crash before computing local state.
  QString recoveryErr;
  if (!recoverPendingRollbacks(stateDir, &recoveryErr)) {
    res.outcome = Outcome::Error;
    res.message = recoveryErr;
    return res;
  }

  bool stateOk = false;
  QJsonObject state = readStateObject(stateDir, &stateOk);
  if (!stateOk) {
    res.outcome = Outcome::Error;
    res.message = QStringLiteral("Local save sync state file is damaged.");
    return res;
  }
  QJsonObject gamesObj = state.value(QStringLiteral("games")).toObject();
  QJsonObject gameState = gamesObj.value(targets.portableId).toObject();
  const QString lastSyncedHash = gameState.value(QStringLiteral("lastSyncedHash")).toString();

  QVector<CollectedFile> localFiles;
  QString localErr;
  if (!collectLocalFiles(targets.targets, &localFiles, &localErr)) {
    res.outcome = Outcome::Error;
    res.message = localErr;
    return res;
  }
  const QString localHash = combinedHashForEntries(localFiles);
  res.localHash = localHash;

  QString remoteSnapId, remoteSnapDir, remoteErr;
  QJsonObject remoteManifest;
  const RemoteReadStatus remoteStatus = readRemoteLatest(
      syncRoot, targets.portableId, &remoteSnapId, &remoteSnapDir, &remoteManifest, &remoteErr);
  if (remoteStatus == RemoteReadStatus::Incomplete) {
    res.outcome = Outcome::RemoteIncomplete;
    res.message = remoteErr;
    return res;
  }
  const QString remoteHash =
      remoteStatus == RemoteReadStatus::Valid
          ? remoteManifest.value(QStringLiteral("contentHash")).toString()
          : QString();
  res.remoteHash = remoteHash;
  res.snapshotId = remoteSnapId;

  auto saveSuccessState = [&](const QString& syncedHash, const QString& snapId) {
    gameState.insert(QStringLiteral("title"), targets.title);
    gameState.insert(QStringLiteral("lastSyncedHash"), syncedHash);
    gameState.insert(QStringLiteral("lastSnapshotId"), snapId);
    gameState.insert(QStringLiteral("updatedAt"), QDateTime::currentSecsSinceEpoch());
    gameState.remove(QStringLiteral("conflict"));
    gamesObj.insert(targets.portableId, gameState);
    state.insert(QStringLiteral("games"), gamesObj);
    writeStateObject(stateDir, state);
  };

  auto doPush = [&]() -> Result {
    if (localFiles.isEmpty()) {
      res.outcome = Outcome::UpToDate;
      res.message = QStringLiteral("No local saves exist yet.");
      return res;
    }
    QString snapId, pushErr;
    if (!publishRemoteSnapshot(syncRoot, targets.portableId, targets.title, options.machineId,
                               localFiles, localHash, &snapId, &pushErr)) {
      res.outcome = Outcome::Error;
      res.message = pushErr;
      return res;
    }
    saveSuccessState(localHash, snapId);
    res.outcome = Outcome::Pushed;
    res.snapshotId = snapId;
    res.remoteHash = localHash;
    res.message = QStringLiteral("Local saves synced to shared folder.");
    return res;
  };

  auto doPull = [&]() -> Result {
    if (remoteStatus != RemoteReadStatus::Valid) {
      res.outcome = Outcome::Error;
      res.message = QStringLiteral("No verified remote snapshot available to restore.");
      return res;
    }
    // Recheck immediately before modifying live save files so an emulator started during
    // hashing or slow remote reads cannot have its active saves overwritten.
    if (emulatorRunning && emulatorRunning()) {
      res.outcome = Outcome::EmulatorRunning;
      res.message = QStringLiteral("Close the running game or emulator before syncing saves.");
      return res;
    }
    bool rolledBack = false;
    QString pullErr;
    if (!applyRemoteSnapshotWithRollback(targets, remoteSnapDir, remoteManifest, stateDir, options,
                                         &rolledBack, &pullErr)) {
      res.outcome = Outcome::Error;
      res.rolledBack = rolledBack;
      res.message = pullErr;
      return res;
    }
    saveSuccessState(remoteHash, remoteSnapId);
    res.outcome = Outcome::Pulled;
    res.localHash = remoteHash;
    res.message = QStringLiteral("Remote saves restored with pre-restore backup.");
    return res;
  };

  if (mode == SyncMode::ForceKeepLocal) return doPush();
  if (mode == SyncMode::ForceKeepRemote) return doPull();

  // Pure 3-way hash comparison (never uses file modification timestamps).
  if (localHash == remoteHash) {
    if (!localHash.isEmpty()) {
      saveSuccessState(localHash, remoteSnapId);
    }
    res.outcome = Outcome::UpToDate;
    res.message = QStringLiteral("Saves are already up to date.");
    return res;
  }

  if (remoteHash.isEmpty() && !localHash.isEmpty()) {
    return doPush();
  }

  if (localHash.isEmpty() && !remoteHash.isEmpty()) {
    if (lastSyncedHash.isEmpty()) {
      return doPull();
    }
    // Local saves disappeared after a prior sync; treat as conflict instead of silently restoring.
  } else if (localHash == lastSyncedHash && remoteHash != lastSyncedHash) {
    return doPull();
  } else if (remoteHash == lastSyncedHash && localHash != lastSyncedHash) {
    return doPush();
  }

  // Both sides diverged from common ancestor (or no common ancestor with differing content).
  gameState.insert(QStringLiteral("title"), targets.title);
  gameState.insert(
      QStringLiteral("conflict"),
      QJsonObject{
          {QStringLiteral("localHash"), localHash},
          {QStringLiteral("remoteHash"), remoteHash},
          {QStringLiteral("remoteSnapshotId"), remoteSnapId},
          {QStringLiteral("detectedAt"), QDateTime::currentSecsSinceEpoch()},
      });
  gamesObj.insert(targets.portableId, gameState);
  state.insert(QStringLiteral("games"), gamesObj);
  writeStateObject(stateDir, state);

  res.outcome = Outcome::Conflict;
  res.message = QStringLiteral(
      "Both local and remote saves changed since the last sync. Choose Keep Local or Keep Remote.");
  return res;
}

} // namespace

QString portableIdentity(const GameContext& context) {
  const QString src = sanitizeSlug(context.source, 24);
  if (src.isEmpty()) return {};

  const QString serial = sanitizeSlug(context.serialOrTitleId, 64);
  if (!serial.isEmpty()) {
    return src + QLatin1Char(':') + serial;
  }

  if (!context.romPath.isEmpty()) {
    const QFileInfo fi(context.romPath);
    if (fi.isFile() && !fi.isSymLink()) {
      QFile file(context.romPath);
      if (file.open(QIODevice::ReadOnly)) {
        QCryptographicHash hasher(QCryptographicHash::Sha256);
        const qint64 sz = file.size();
        hasher.addData(QByteArray::number(sz));
        hasher.addData(QByteArrayView("\0", 1));
        hasher.addData(file.read(kRomHeadBytes));
        if (sz > kRomHeadBytes) {
          const qint64 tailOffset = qMax(kRomHeadBytes, sz - kRomTailBytes);
          if (file.seek(tailOffset)) {
            hasher.addData(file.read(kRomTailBytes));
          }
        }
        return src + QStringLiteral(":rom-") +
               QString::fromLatin1(hasher.result().toHex()).left(32);
      }
    }
  }

  // App IDs are portable only if they are not machine-local filesystem paths.
  if (!context.appId.isEmpty() && !context.appId.startsWith(QLatin1Char('/')) &&
      !context.appId.contains(QLatin1Char('/')) && !context.appId.contains(QLatin1Char('\\'))) {
    const QString idSlug = sanitizeSlug(context.appId, 64);
    if (!idSlug.isEmpty()) return src + QLatin1Char(':') + idSlug;
  }

  return {};
}

TargetSet buildTargetSet(const GameContext& context, const SaveLayout& layout) {
  TargetSet set;
  set.portableId = portableIdentity(context);
  set.title = context.title;
  set.shared = layout.shared;
  if (!layout.valid()) return set;

  QSet<QString> usedRoles;
  auto uniqueRole = [&](const QString& preferred) -> QString {
    QString base = sanitizeSlug(preferred, 64);
    if (base.isEmpty()) base = QStringLiteral("save");
    QString candidate = base;
    for (int i = 2; usedRoles.contains(candidate); ++i) {
      candidate = base + QLatin1Char('-') + QString::number(i);
    }
    usedRoles.insert(candidate);
    return candidate;
  };

  auto portableRoleFor = [&](const QString& localPath, const QString& mappedRole,
                             bool isTree) -> QString {
    if (!mappedRole.isEmpty() && mappedRole != localPath &&
        !mappedRole.startsWith(QLatin1Char('/'))) {
      return uniqueRole(mappedRole);
    }
    const QFileInfo fi(localPath);
    return uniqueRole(isTree ? (QStringLiteral("tree-") + fi.fileName())
                             : (QStringLiteral("file-") + fi.suffix().toLower()));
  };

  // SaveLayout::relocationFiles and relocationTrees map localPath -> portable role.
  if (!layout.relocationFiles.isEmpty() || !layout.relocationTrees.isEmpty()) {
    for (auto it = layout.relocationFiles.constBegin(); it != layout.relocationFiles.constEnd();
         ++it) {
      const QString localPath = it.key();
      set.targets.append({portableRoleFor(localPath, it.value(), false), localPath, false, {}, {}});
    }
    for (auto it = layout.relocationTrees.constBegin(); it != layout.relocationTrees.constEnd();
         ++it) {
      const QString localPath = it.key();
      set.targets.append({portableRoleFor(localPath, it.value(), true), localPath, true,
                          layout.patterns, layout.relativePattern});
    }
    return set;
  }

  for (const QString& f : layout.files) {
    set.targets.append({portableRoleFor(f, {}, false), f, false, {}, {}});
  }
  for (const QString& t : layout.trees) {
    set.targets.append({portableRoleFor(t, {}, true), t, true, layout.patterns,
                        layout.relativePattern});
  }
  return set;
}

bool recoverPendingRollbacks(const QString& stateDir, QString* error) {
  if (stateDir.isEmpty()) return true;
  const QString dirPath = recoveryDirFor(stateDir);
  if (!QFileInfo::exists(dirPath)) return true;
  if (!noSymlinkComponents(dirPath) || !QFileInfo(dirPath).isDir()) {
    if (error) *error = QStringLiteral("Save sync recovery directory is unsafe or invalid.");
    return false;
  }
  const QDir dir(dirPath);
  const QStringList journals = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
  for (const QString& file : journals) {
    if (!replayRecoveryJournal(dir.filePath(file), error)) {
      return false;
    }
  }
  return true;
}

QString computeLocalHash(const QVector<RoleTarget>& targets, QString* error) {
  QVector<CollectedFile> files;
  if (!collectLocalFiles(targets, &files, error)) return {};
  return combinedHashForEntries(files);
}

bool verifyRemoteSnapshot(const QString& snapshotDir, QJsonObject* manifestOut, QString* error) {
  const auto fail = [&](const QString& msg) {
    if (error) *error = msg;
    return false;
  };
  if (snapshotDir.isEmpty() || !noSymlinkComponents(snapshotDir)) {
    return fail(QStringLiteral("Remote snapshot path is invalid or contains a symbolic link."));
  }
  const QString manifestPath = snapshotDir + QStringLiteral("/manifest.json");
  if (!QFileInfo::exists(manifestPath) || !noSymlinkComponents(manifestPath)) {
    return fail(QStringLiteral("Remote snapshot manifest is missing (incomplete transfer)."));
  }
  QFile mf(manifestPath);
  if (!mf.open(QIODevice::ReadOnly) || mf.size() > 4 * 1024 * 1024) {
    return fail(QStringLiteral("Could not read remote snapshot manifest."));
  }
  const QJsonDocument doc = QJsonDocument::fromJson(mf.readAll());
  if (!doc.isObject()) return fail(QStringLiteral("Remote snapshot manifest is corrupt JSON."));
  const QJsonObject manifest = doc.object();
  if (manifest.value(QStringLiteral("format")).toInt() != kManifestFormat) {
    return fail(QStringLiteral("Unsupported remote snapshot manifest version."));
  }
  const QString expectedContentHash = manifest.value(QStringLiteral("contentHash")).toString();
  const QJsonArray files = manifest.value(QStringLiteral("files")).toArray();
  if (files.isEmpty() || files.size() > kMaxFilesPerGame) {
    return fail(QStringLiteral("Remote snapshot has an invalid file list."));
  }

  QVector<CollectedFile> verified;
  verified.reserve(files.size());
  qint64 totalBytes = 0;
  for (const QJsonValue& val : files) {
    const QJsonObject entry = val.toObject();
    const QString role = entry.value(QStringLiteral("role")).toString();
    const QString relPath = entry.value(QStringLiteral("relPath")).toString();
    const QString expectedSha = entry.value(QStringLiteral("sha256")).toString();
    const qint64 expectedSize = entry.value(QStringLiteral("size")).toInteger(-1);
    if (!validRoleName(role) || !validRelPath(relPath) || expectedSha.size() != 64 ||
        expectedSize < 0 || expectedSize > kMaxFileBytes) {
      return fail(QStringLiteral("Remote snapshot contains an invalid file entry."));
    }
    totalBytes += expectedSize;
    if (totalBytes > kMaxTotalBytes) {
      return fail(QStringLiteral("Remote snapshot exceeds maximum sync size."));
    }
    const QString filePath =
        snapshotDir + QStringLiteral("/files/") + role + QLatin1Char('/') + relPath;
    if (!noSymlinkComponents(filePath)) {
      return fail(QStringLiteral("Remote snapshot file contains a symbolic link."));
    }
    const QFileInfo fi(filePath);
    if (!fi.isFile() || fi.size() != expectedSize) {
      return fail(QStringLiteral("Remote snapshot file is missing or incomplete."));
    }
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
      return fail(QStringLiteral("Could not read remote snapshot file."));
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&f) || QString::fromLatin1(hasher.result().toHex()) != expectedSha) {
      return fail(QStringLiteral("Remote snapshot file failed SHA-256 verification."));
    }
    verified.append({role, relPath, filePath, expectedSha, expectedSize});
  }
  std::sort(verified.begin(), verified.end(), [](const CollectedFile& a, const CollectedFile& b) {
    if (a.role != b.role) return a.role < b.role;
    return a.relPath < b.relPath;
  });
  if (combinedHashForEntries(verified) != expectedContentHash) {
    return fail(QStringLiteral("Remote snapshot combined content hash mismatch."));
  }
  if (manifestOut) *manifestOut = manifest;
  return true;
}

Result sync(const TargetSet& targets, const QString& syncRoot, const QString& stateDir,
            const std::function<bool()>& emulatorRunning, const Options& options) {
  return runSyncInternal(targets, syncRoot, stateDir, emulatorRunning, options, SyncMode::Normal);
}

Result resolveConflictKeepLocal(const TargetSet& targets, const QString& syncRoot,
                                const QString& stateDir,
                                const std::function<bool()>& emulatorRunning,
                                const Options& options) {
  return runSyncInternal(targets, syncRoot, stateDir, emulatorRunning, options,
                         SyncMode::ForceKeepLocal);
}

Result resolveConflictKeepRemote(const TargetSet& targets, const QString& syncRoot,
                                 const QString& stateDir,
                                 const std::function<bool()>& emulatorRunning,
                                 const Options& options) {
  return runSyncInternal(targets, syncRoot, stateDir, emulatorRunning, options,
                         SyncMode::ForceKeepRemote);
}

QVector<ConflictInfo> loadConflicts(const QString& stateDir) {
  QVector<ConflictInfo> out;
  bool ok = false;
  const QJsonObject state = readStateObject(stateDir, &ok);
  if (!ok) return out;
  const QJsonObject games = state.value(QStringLiteral("games")).toObject();
  for (auto it = games.constBegin(); it != games.constEnd(); ++it) {
    const QJsonObject g = it.value().toObject();
    if (!g.value(QStringLiteral("conflict")).isObject()) continue;
    const QJsonObject c = g.value(QStringLiteral("conflict")).toObject();
    out.append(ConflictInfo{
        it.key(),
        g.value(QStringLiteral("title")).toString(),
        c.value(QStringLiteral("localHash")).toString(),
        c.value(QStringLiteral("remoteHash")).toString(),
        c.value(QStringLiteral("remoteSnapshotId")).toString(),
        c.value(QStringLiteral("detectedAt")).toInteger(0),
    });
  }
  return out;
}

bool enqueuePendingJob(const QString& stateDir, const PendingJob& job, QString* error) {
  if (!validPortableId(job.portableId) || job.targets.isEmpty()) {
    if (error) *error = QStringLiteral("Invalid pending save sync job.");
    return false;
  }
  if (!noSymlinkComponents(stateDir) || !QDir().mkpath(stateDir)) {
    if (error) *error = QStringLiteral("Save sync state folder is unavailable.");
    return false;
  }
  QLockFile lock(QDir::cleanPath(stateDir) + QStringLiteral("/save-sync-pending.lock"));
  lock.setStaleLockTime(30000);
  if (!lock.tryLock(2000)) {
    if (error) *error = QStringLiteral("Pending save sync queue is busy.");
    return false;
  }
  QVector<PendingJob> jobs = loadPendingJobs(stateDir);
  bool replaced = false;
  for (PendingJob& existing : jobs) {
    if (existing.portableId == job.portableId) {
      existing = job;
      existing.stablePolls = 0;
      existing.lastObservedHash.clear();
      if (existing.queuedAt <= 0) existing.queuedAt = QDateTime::currentSecsSinceEpoch();
      replaced = true;
      break;
    }
  }
  if (!replaced) {
    PendingJob copy = job;
    copy.stablePolls = 0;
    copy.lastObservedHash.clear();
    if (copy.queuedAt <= 0) copy.queuedAt = QDateTime::currentSecsSinceEpoch();
    jobs.append(copy);
  }

  QJsonArray arr;
  for (const PendingJob& j : jobs) {
    QJsonArray tArr;
    for (const RoleTarget& t : j.targets) tArr.append(roleTargetToJson(t));
    arr.append(QJsonObject{
        {QStringLiteral("portableId"), j.portableId},
        {QStringLiteral("title"), j.title},
        {QStringLiteral("source"), j.source},
        {QStringLiteral("shared"), j.shared},
        {QStringLiteral("allowSharedContainer"), j.allowSharedContainer},
        {QStringLiteral("targets"), tArr},
        {QStringLiteral("queuedAt"), j.queuedAt},
        {QStringLiteral("lastObservedHash"), j.lastObservedHash},
        {QStringLiteral("stablePolls"), j.stablePolls},
    });
  }
  const QJsonObject doc{{QStringLiteral("format"), kStateFormat}, {QStringLiteral("jobs"), arr}};
  if (!writeFileAtomic(pendingFilePath(stateDir),
                       QJsonDocument(doc).toJson(QJsonDocument::Indented), true)) {
    if (error) *error = QStringLiteral("Could not persist pending save sync job.");
    return false;
  }
  return true;
}

QVector<PendingJob> loadPendingJobs(const QString& stateDir) {
  QVector<PendingJob> out;
  const QString path = pendingFilePath(stateDir);
  QFile file(path);
  if (!file.exists() || !noSymlinkComponents(path) || file.size() > 4 * 1024 * 1024 ||
      !file.open(QIODevice::ReadOnly)) {
    return out;
  }
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject() || doc.object().value(QStringLiteral("format")).toInt() != kStateFormat) {
    return out;
  }
  for (const QJsonValue& val : doc.object().value(QStringLiteral("jobs")).toArray()) {
    const QJsonObject o = val.toObject();
    PendingJob j;
    j.portableId = o.value(QStringLiteral("portableId")).toString();
    j.title = o.value(QStringLiteral("title")).toString();
    j.source = o.value(QStringLiteral("source")).toString();
    j.shared = o.value(QStringLiteral("shared")).toBool();
    j.allowSharedContainer = o.value(QStringLiteral("allowSharedContainer")).toBool();
    j.queuedAt = o.value(QStringLiteral("queuedAt")).toInteger(0);
    j.lastObservedHash = o.value(QStringLiteral("lastObservedHash")).toString();
    j.stablePolls = o.value(QStringLiteral("stablePolls")).toInt(0);
    for (const QJsonValue& tv : o.value(QStringLiteral("targets")).toArray()) {
      j.targets.append(roleTargetFromJson(tv.toObject()));
    }
    if (validPortableId(j.portableId) && !j.targets.isEmpty()) out.append(j);
  }
  return out;
}

PendingPassReport processPendingJobs(const QString& stateDir, const QString& syncRoot,
                                     const std::function<bool()>& emulatorRunning,
                                     int requiredStablePolls, const Options& options) {
  PendingPassReport report;
  const QVector<PendingJob> current = loadPendingJobs(stateDir);
  if (current.isEmpty()) return report;

  QLockFile lock(QDir::cleanPath(stateDir) + QStringLiteral("/save-sync-pending.lock"));
  lock.setStaleLockTime(30000);
  if (!lock.tryLock(500)) {
    report.deferred = current.size();
    return report;
  }

  QVector<PendingJob> jobs = loadPendingJobs(stateDir);
  QVector<PendingJob> remaining;
  const int needed = qMax(1, requiredStablePolls);

  for (PendingJob& job : jobs) {
    if (emulatorRunning && emulatorRunning()) {
      remaining.append(job);
      ++report.deferred;
      continue;
    }
    QString hashErr;
    const QString observedHash = computeLocalHash(job.targets, &hashErr);
    if (!hashErr.isEmpty()) {
      report.errors.append(hashErr);
      remaining.append(job);
      ++report.deferred;
      continue;
    }
    if (observedHash == job.lastObservedHash && job.stablePolls > 0) {
      ++job.stablePolls;
    } else {
      job.lastObservedHash = observedHash;
      job.stablePolls = 1;
    }
    if (job.stablePolls < needed) {
      remaining.append(job);
      ++report.deferred;
      continue;
    }

    TargetSet targetSet{job.portableId, job.title, job.shared, job.targets};
    Options jobOpts = options;
    jobOpts.allowSharedContainer = job.allowSharedContainer;
    const Result r = sync(targetSet, syncRoot, stateDir, emulatorRunning, jobOpts);
    switch (r.outcome) {
    case Outcome::UpToDate:
    case Outcome::Pushed:
    case Outcome::Pulled:
      ++report.completed;
      break;
    case Outcome::Conflict:
      report.conflicts.append(ConflictInfo{job.portableId, job.title, r.localHash, r.remoteHash,
                                           r.snapshotId, QDateTime::currentSecsSinceEpoch()});
      break;
    case Outcome::SyncRootUnavailable:
    case Outcome::RemoteIncomplete:
    case Outcome::EmulatorRunning:
      remaining.append(job);
      ++report.deferred;
      break;
    case Outcome::SharedRefused:
    case Outcome::InvalidTarget:
    case Outcome::Error:
      report.errors.append(r.message);
      break;
    }
  }

  QJsonArray arr;
  for (const PendingJob& j : remaining) {
    QJsonArray tArr;
    for (const RoleTarget& t : j.targets) tArr.append(roleTargetToJson(t));
    arr.append(QJsonObject{
        {QStringLiteral("portableId"), j.portableId},
        {QStringLiteral("title"), j.title},
        {QStringLiteral("source"), j.source},
        {QStringLiteral("shared"), j.shared},
        {QStringLiteral("allowSharedContainer"), j.allowSharedContainer},
        {QStringLiteral("targets"), tArr},
        {QStringLiteral("queuedAt"), j.queuedAt},
        {QStringLiteral("lastObservedHash"), j.lastObservedHash},
        {QStringLiteral("stablePolls"), j.stablePolls},
    });
  }
  const QJsonObject doc{{QStringLiteral("format"), kStateFormat}, {QStringLiteral("jobs"), arr}};
  writeFileAtomic(pendingFilePath(stateDir),
                  QJsonDocument(doc).toJson(QJsonDocument::Indented), true);
  return report;
}

QString defaultStateDir() {
  const QString xdgState = qEnvironmentVariable("XDG_STATE_HOME").trimmed();
  const QString base =
      !xdgState.isEmpty() ? xdgState : QDir::homePath() + QStringLiteral("/.local/state");
  return QDir::cleanPath(base + QStringLiteral("/omakade"));
}

QString defaultMachineId() {
  const QString host = sanitizeSlug(QHostInfo::localHostName(), 48);
  return host.isEmpty() ? QStringLiteral("linux") : host;
}

QString ludusaviExecutable() {
  return QStandardPaths::findExecutable(QStringLiteral("ludusavi"));
}

QStringList ludusaviArguments(const QString& action, const QString& gameTitle,
                              const QString& backupPath) {
  if (action != QStringLiteral("backup") && action != QStringLiteral("restore")) return {};
  const QString cleanTitle = gameTitle.trimmed();
  if (cleanTitle.isEmpty() || cleanTitle.size() > 256 || cleanTitle.contains(QChar::Null)) {
    return {};
  }
  for (const QChar c : cleanTitle) {
    if (c.category() == QChar::Other_Control) return {};
  }
  QStringList args{action, QStringLiteral("--force")};
  if (!backupPath.isEmpty()) {
    args << QStringLiteral("--path") << QDir::cleanPath(backupPath);
  }
  args << QStringLiteral("--") << cleanTitle;
  return args;
}

bool runLudusavi(const QString& action, const QString& gameTitle, const QString& backupPath,
                 QString* output, QString* error, int timeoutMs) {
  const QString exe = ludusaviExecutable();
  if (exe.isEmpty()) {
    if (error) *error = QStringLiteral("Ludusavi is not installed on PATH.");
    return false;
  }
  const QStringList args = ludusaviArguments(action, gameTitle, backupPath);
  if (args.isEmpty()) {
    if (error) *error = QStringLiteral("Invalid Ludusavi action or game title.");
    return false;
  }
  QProcess proc;
  proc.start(exe, args);
  if (!proc.waitForStarted(5000)) {
    if (error) *error = QStringLiteral("Could not launch Ludusavi.");
    return false;
  }
  if (!proc.waitForFinished(qBound(1000, timeoutMs, 300000))) {
    proc.kill();
    proc.waitForFinished(2000);
    if (error) *error = QStringLiteral("Ludusavi timed out.");
    return false;
  }
  const QString combined = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError()).trimmed();
  if (output) *output = combined;
  if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
    if (error) {
      *error = combined.isEmpty() ? QStringLiteral("Ludusavi exited with an error.") : combined;
    }
    return false;
  }
  return true;
}

} // namespace SaveSync
