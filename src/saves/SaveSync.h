#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

struct SaveLayout;

// Crash-safe, 3-way hash cross-machine save synchronization with immutable snapshots,
// manifest-last atomic publication, verified pre-restore rollback, shared-container refusal,
// and persistent headless post-exit job stabilization for omakade-sessiond.
namespace SaveSync {

struct GameContext {
  QString source;
  QString appId;
  QString title;
  QString romPath;
  QString serialOrTitleId;
  QString core;
  bool flatpak = false;
};

struct RoleTarget {
  QString role;
  QString localPath;
  bool isTree = false;
  QStringList patterns;
  QString relativePattern;
};

struct TargetSet {
  QString portableId;
  QString title;
  bool shared = false;
  QVector<RoleTarget> targets;
};

struct Options {
  bool allowSharedContainer = false;
  QString machineId;
  // Test hook for injecting write failures during pull to prove rollback integrity.
  std::function<bool(const QString& destination, const QByteArray& bytes)> writeFile;
};

enum class Outcome {
  UpToDate,
  Pushed,
  Pulled,
  Conflict,
  SharedRefused,
  SyncRootUnavailable,
  RemoteIncomplete,
  EmulatorRunning,
  InvalidTarget,
  Error,
};

struct Result {
  Outcome outcome = Outcome::Error;
  QString portableId;
  QString localHash;
  QString remoteHash;
  QString snapshotId;
  QString message;
  bool rolledBack = false;
};

struct ConflictInfo {
  QString portableId;
  QString title;
  QString localHash;
  QString remoteHash;
  QString remoteSnapshotId;
  qint64 detectedAt = 0;
};

struct PendingJob {
  QString portableId;
  QString title;
  QString source;
  bool shared = false;
  bool allowSharedContainer = false;
  QVector<RoleTarget> targets;
  qint64 queuedAt = 0;
  qint64 launchedAt = 0;
  QString launchHash;
  bool hasLaunchHash = false;
  bool seenRunning = false;
  QString lastObservedHash;
  int stablePolls = 0;
  int failedAttempts = 0;
  qint64 nextRetryAt = 0;
};

struct PendingPassReport {
  int completed = 0;
  int deferred = 0;
  QVector<ConflictInfo> conflicts;
  QStringList errors;
};

// Computes a machine-independent portable game identifier. Never hashes absolute directory paths.
[[nodiscard]] QString portableIdentity(const GameContext& context);

// Maps a resolved SaveLayout onto machine-independent save roles.
[[nodiscard]] TargetSet buildTargetSet(const GameContext& context, const SaveLayout& layout);

// Deterministic SHA-256 over all regular files in targets (returns empty if no files exist,
// or nullopt-equivalent via errorOut if a symlink or unreadable file is encountered).
[[nodiscard]] QString computeLocalHash(const QVector<RoleTarget>& targets, QString* error = nullptr);

// Reads and fully SHA-256 verifies a remote snapshot directory.
[[nodiscard]] bool verifyRemoteSnapshot(const QString& snapshotDir, QJsonObject* manifestOut,
                                        QString* error = nullptr);

// Recovers any interrupted remote pull left behind by an earlier crash before launching
// or running another sync. Serialized under save-sync.lock and defers if an emulator is
// currently running. Returns false if recovery was deferred or could not be restored.
[[nodiscard]] bool recoverPendingRollbacks(const QString& stateDir,
                                           const std::function<bool()>& emulatorRunning = {},
                                           QString* error = nullptr);

// True when one or more unresolved pre-restore recovery journals remain on disk.
[[nodiscard]] bool hasPendingRecovery(const QString& stateDir);

// Marks pending jobs as having observed a running game session so post-exit sync does not
// prematurely drop jobs during slow cold starts or before an emulator writes saves.
// When activeSources is non-empty, only jobs matching an active source are marked.
bool markPendingJobsRunning(const QString& stateDir, const QStringList& activeSources = {});

// Performs 3-way hash sync (localHash, remoteHash, lastSyncedHash). Never uses mtime.
Result sync(const TargetSet& targets, const QString& syncRoot, const QString& stateDir,
            const std::function<bool()>& emulatorRunning, const Options& options = {});

Result resolveConflictKeepLocal(const TargetSet& targets, const QString& syncRoot,
                                const QString& stateDir,
                                const std::function<bool()>& emulatorRunning,
                                const Options& options = {});

Result resolveConflictKeepRemote(const TargetSet& targets, const QString& syncRoot,
                                 const QString& stateDir,
                                 const std::function<bool()>& emulatorRunning,
                                 const Options& options = {});

[[nodiscard]] QVector<ConflictInfo> loadConflicts(const QString& stateDir);

// Persistent post-exit sync queue used by omakade-sessiond and headless launches.
bool enqueuePendingJob(const QString& stateDir, const PendingJob& job, QString* error = nullptr);
[[nodiscard]] QVector<PendingJob> loadPendingJobs(const QString& stateDir);
PendingPassReport processPendingJobs(const QString& stateDir, const QString& syncRoot,
                                     const std::function<bool()>& emulatorRunning,
                                     int requiredStablePolls = 2, const Options& options = {});

// Default paths for machine-local state.
[[nodiscard]] QString defaultStateDir();
[[nodiscard]] QString defaultMachineId();

// Optional Ludusavi integration hook for PC game saves.
[[nodiscard]] QString ludusaviExecutable();
[[nodiscard]] QStringList ludusaviArguments(const QString& action, const QString& gameTitle,
                                            const QString& backupPath = {});
bool runLudusavi(const QString& action, const QString& gameTitle, const QString& backupPath,
                 QString* output, QString* error, int timeoutMs = 60000);

} // namespace SaveSync
