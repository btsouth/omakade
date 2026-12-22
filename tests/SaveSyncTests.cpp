#include "backup/BackupArchive.h"
#include "backup/BackupDatabase.h"
#include "backup/BackupSnapshot.h"
#include "highlights/HighlightClips.h"
#include "highlights/MediaLibrary.h"
#include "library/DiskUsageScanner.h"
#include "library/GameRoles.h"
#include "library/LibraryFilterModel.h"
#include "library/SavedFilterRules.h"
#include "library/UnifiedGameModel.h"
#include "saves/SaveLayouts.h"
#include "saves/SaveSetStore.h"
#include "saves/SaveSync.h"
#include "tracking/SessionDatabase.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QtTest>

#include <unistd.h>

namespace {

void writeBytes(const QString& path, const QByteArray& bytes) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(f.write(bytes), bytes.size());
  f.close();
}

QByteArray readBytes(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return {};
  return f.readAll();
}

} // namespace

class SaveSyncTests final : public QObject {
  Q_OBJECT

private slots:
  void portableIdentityIsPathIndependent();
  void threeWaySyncHandlesClockSkewAndDifferentLocalPaths();
  void simultaneousEditsTriggerConflictWithoutOverwriting();
  void sharedContainersRefusedUnlessExplicit();
  void missingMountAndInterruptedTransfersFailSafely();
  void symlinksRefusedOnLocalAndRemote();
  void pullRollsBackOnWriteFailure();
  void pullDeletesRemovedSlotsEnforcesTreeFilterAndRecoversCrashJournal();
  void competingHeadsKeepLocalDeletionAndPendingLaunchGrace();
  void legacySnapshotsRetentionStagingPostDeletionAndFirstLaunchGrace();
  void pendingJobsStabilizeAndSurviveOfflineMount();
  void ludusaviArgumentsAreStrict();
  void diskUsageSteamAcfSheetHardlinksSymlinkLoopAndBounds();
  void mediaLibraryIndexesOwnedScreenshotsAndRefusesForeignTrash();
  void gameNotesAndSortBySizeRoundTripBackupV3();
};

void SaveSyncTests::portableIdentityIsPathIndependent() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QByteArray romData = QByteArray(1024 * 64, 'M') + "SUPER-METROID-HEADER";
  const QString romA = dir.filePath(QStringLiteral("machineA/ROMs/SNES/Super Metroid.sfc"));
  const QString romB = dir.filePath(QStringLiteral("machineB/sd/games/snes/metroid.sfc"));
  writeBytes(romA, romData);
  writeBytes(romB, romData);

  SaveSync::GameContext ctxA{QStringLiteral("RetroArch"), {}, QStringLiteral("Super Metroid"), romA,
                             {}, QStringLiteral("snes9x_libretro.so"), false};
  SaveSync::GameContext ctxB{QStringLiteral("RetroArch"), {}, QStringLiteral("Super Metroid"), romB,
                             {}, QStringLiteral("snes9x_libretro.so"), true};

  const QString idA = SaveSync::portableIdentity(ctxA);
  const QString idB = SaveSync::portableIdentity(ctxB);
  QVERIFY(!idA.isEmpty());
  QCOMPARE(idA, idB);
  QVERIFY(idA.startsWith(QStringLiteral("retroarch:rom-")));

  // Absolute path appId without ROM file must never produce a machine-local path hash.
  SaveSync::GameContext unportable{QStringLiteral("RetroArch"),
                                   QStringLiteral("/home/user/ROMs/missing.sfc"),
                                   QStringLiteral("Missing"), {}, {}, {}, false};
  QVERIFY(SaveSync::portableIdentity(unportable).isEmpty());

  // Serial/title ID takes precedence when present.
  SaveSync::GameContext ps2{QStringLiteral("PCSX2"), {}, QStringLiteral("FFX"), romA,
                            QStringLiteral("SLUS-20312"), {}, false};
  QCOMPARE(SaveSync::portableIdentity(ps2), QStringLiteral("pcsx2:slus-20312"));
}

void SaveSyncTests::threeWaySyncHandlesClockSkewAndDifferentLocalPaths() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString stateA = dir.filePath(QStringLiteral("stateA"));
  const QString stateB = dir.filePath(QStringLiteral("stateB"));
  QVERIFY(QDir().mkpath(syncRoot));

  // Use real resolveSaveLayout() with different filenames and home roots on two machines!
  const QString homeA = dir.filePath(QStringLiteral("homeA"));
  const QString homeB = dir.filePath(QStringLiteral("homeB"));
  const QString raCfgA = homeA + QStringLiteral("/.config/retroarch/retroarch.cfg");
  const QString raCfgB = homeB + QStringLiteral("/.config/retroarch/retroarch.cfg");
  writeBytes(raCfgA, "savefile_directory = \"~/saves\"\n");
  writeBytes(raCfgB, "savefile_directory = \"~/flatpak-saves\"\n");

  const QString romA = homeA + QStringLiteral("/roms/Zelda (USA).sfc");
  const QString romB = homeB + QStringLiteral("/roms/zelda.sfc");
  writeBytes(romA, "ZELDA-ALTTP-ROM");
  writeBytes(romB, "ZELDA-ALTTP-ROM");

  const SaveLayout layoutA = resolveSaveLayout(
      {{"source", "RetroArch"}, {"game", romA}, {"core", "snes9x_libretro.so"}}, homeA, raCfgA);
  const SaveLayout layoutB = resolveSaveLayout(
      {{"source", "RetroArch"}, {"game", romB}, {"core", "snes9x_libretro.so"}}, homeB, raCfgB);
  QVERIFY2(layoutA.valid(), qPrintable(layoutA.error));
  QVERIFY2(layoutB.valid(), qPrintable(layoutB.error));

  const QString saveA = homeA + QStringLiteral("/saves/Zelda (USA).srm");
  const QString saveB = homeB + QStringLiteral("/flatpak-saves/zelda.srm");
  writeBytes(saveA, "PROGRESS-DUNGEON-1");

  const auto targetsA = SaveSync::buildTargetSet(
      {QStringLiteral("RetroArch"), {}, QStringLiteral("Zelda"), romA, {}, {}, false}, layoutA);
  const auto targetsB = SaveSync::buildTargetSet(
      {QStringLiteral("RetroArch"), {}, QStringLiteral("Zelda"), romB, {}, {}, false}, layoutB);
  QCOMPARE(targetsA.portableId, targetsB.portableId);

  const auto notRunning = [] { return false; };

  // Machine A pushes initial save.
  const auto push1 = SaveSync::sync(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(push1.outcome, SaveSync::Outcome::Pushed);

  // Machine B (Flatpak, no local save yet) pulls cleanly.
  const auto pull1 = SaveSync::sync(targetsB, syncRoot, stateB, notRunning);
  QCOMPARE(pull1.outcome, SaveSync::Outcome::Pulled);
  QCOMPARE(readBytes(saveB), QByteArray("PROGRESS-DUNGEON-1"));

  // Machine B edits save AND gets an intentionally OLDER mtime (simulated clock skew of -24h).
  writeBytes(saveB, "PROGRESS-DUNGEON-2");
  {
    QFile f(saveB);
    QVERIFY(f.open(QIODevice::ReadWrite));
    QVERIFY(f.setFileTime(QDateTime::currentDateTimeUtc().addDays(-1), QFileDevice::FileModificationTime));
  }
  const auto push2 = SaveSync::sync(targetsB, syncRoot, stateB, notRunning);
  QCOMPARE(push2.outcome, SaveSync::Outcome::Pushed);

  // Machine A fast-forwards to Machine B's newer hash despite older mtime!
  const auto pull2 = SaveSync::sync(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(pull2.outcome, SaveSync::Outcome::Pulled);
  QCOMPARE(readBytes(saveA), QByteArray("PROGRESS-DUNGEON-2"));
}

void SaveSyncTests::simultaneousEditsTriggerConflictWithoutOverwriting() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString stateA = dir.filePath(QStringLiteral("stateA"));
  const QString stateB = dir.filePath(QStringLiteral("stateB"));
  QVERIFY(QDir().mkpath(syncRoot));

  const QString saveA = dir.filePath(QStringLiteral("a/save.srm"));
  const QString saveB = dir.filePath(QStringLiteral("b/save.srm"));
  writeBytes(saveA, "COMMON-ANCESTOR");

  const SaveSync::TargetSet targetsA{QStringLiteral("retroarch:testgame"), QStringLiteral("Test"),
                                     false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
  const SaveSync::TargetSet targetsB{QStringLiteral("retroarch:testgame"), QStringLiteral("Test"),
                                     false, {{QStringLiteral("sram"), saveB, false, {}, {}}}};
  const auto notRunning = [] { return false; };

  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);
  QCOMPARE(SaveSync::sync(targetsB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Pulled);

  // Both machines edit offline from the same common ancestor.
  writeBytes(saveA, "MACHINE-A-BRANCH");
  writeBytes(saveB, "MACHINE-B-BRANCH");

  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);

  // Machine B sync detects conflict and refuses to overwrite either side.
  const auto conflictRes = SaveSync::sync(targetsB, syncRoot, stateB, notRunning);
  QCOMPARE(conflictRes.outcome, SaveSync::Outcome::Conflict);
  QCOMPARE(readBytes(saveB), QByteArray("MACHINE-B-BRANCH"));
  QCOMPARE(SaveSync::loadConflicts(stateB).size(), 1);

  // Resolving Keep Remote restores Machine A's save and clears the conflict.
  const auto resolved = SaveSync::resolveConflictKeepRemote(targetsB, syncRoot, stateB, notRunning);
  QCOMPARE(resolved.outcome, SaveSync::Outcome::Pulled);
  QCOMPARE(readBytes(saveB), QByteArray("MACHINE-A-BRANCH"));
  QVERIFY(SaveSync::loadConflicts(stateB).isEmpty());
}

void SaveSyncTests::sharedContainersRefusedUnlessExplicit() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString state = dir.filePath(QStringLiteral("state"));
  QVERIFY(QDir().mkpath(syncRoot));

  const QString card = dir.filePath(QStringLiteral("pcsx2/Mcd001.ps2"));
  writeBytes(card, "SHARED-PS2-MEMCARD");

  SaveLayout sharedLayout;
  sharedLayout.shared = true;
  sharedLayout.files = {card};
  sharedLayout.relocationFiles.insert(card, QStringLiteral("card"));

  const auto targets = SaveSync::buildTargetSet(
      {QStringLiteral("PCSX2"), {}, QStringLiteral("Game"), {}, QStringLiteral("SLUS-00001"), {}, false},
      sharedLayout);
  const auto notRunning = [] { return false; };

  QCOMPARE(SaveSync::sync(targets, syncRoot, state, notRunning).outcome,
           SaveSync::Outcome::SharedRefused);

  SaveSync::Options explicitShared;
  explicitShared.allowSharedContainer = true;
  QCOMPARE(SaveSync::sync(targets, syncRoot, state, notRunning, explicitShared).outcome,
           SaveSync::Outcome::Pushed);
}

void SaveSyncTests::missingMountAndInterruptedTransfersFailSafely() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString state = dir.filePath(QStringLiteral("state"));
  const QString save = dir.filePath(QStringLiteral("save.srm"));
  writeBytes(save, "LOCAL-GOOD");

  const SaveSync::TargetSet targets{QStringLiteral("retroarch:offline"), QStringLiteral("Offline"),
                                    false, {{QStringLiteral("sram"), save, false, {}, {}}}};
  const auto notRunning = [] { return false; };

  // Unmounted / missing sync root.
  QCOMPARE(SaveSync::sync(targets, dir.filePath(QStringLiteral("unmounted-nas")), state, notRunning).outcome,
           SaveSync::Outcome::SyncRootUnavailable);

  // Push once, then corrupt remote file bytes -> RemoteIncomplete, local untouched!
  QVERIFY(QDir().mkpath(syncRoot));
  const auto pushed = SaveSync::sync(targets, syncRoot, state, notRunning);
  QCOMPARE(pushed.outcome, SaveSync::Outcome::Pushed);

  const QString remoteFile =
      syncRoot + QStringLiteral("/games/retroarch_offline/snapshots/") + pushed.snapshotId +
      QStringLiteral("/files/sram/data");
  writeBytes(remoteFile, "CORRUPTED-PARTIAL-BYTES");

  const auto corruptRes = SaveSync::sync(targets, syncRoot, state, notRunning);
  QCOMPARE(corruptRes.outcome, SaveSync::Outcome::RemoteIncomplete);
  QCOMPARE(readBytes(save), QByteArray("LOCAL-GOOD"));

  // Missing manifest (interrupted transfer before manifest-last publication) -> RemoteIncomplete!
  const QString manifestPath =
      syncRoot + QStringLiteral("/games/retroarch_offline/snapshots/") + pushed.snapshotId +
      QStringLiteral("/manifest.json");
  QVERIFY(QFile::remove(manifestPath));
  QCOMPARE(SaveSync::sync(targets, syncRoot, state, notRunning).outcome,
           SaveSync::Outcome::RemoteIncomplete);
}

void SaveSyncTests::symlinksRefusedOnLocalAndRemote() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString state = dir.filePath(QStringLiteral("state"));
  QVERIFY(QDir().mkpath(syncRoot));

  const QString realFile = dir.filePath(QStringLiteral("real.srm"));
  const QString linkFile = dir.filePath(QStringLiteral("link.srm"));
  writeBytes(realFile, "SECRET");
  QCOMPARE(::symlink(QFile::encodeName(realFile).constData(),
                     QFile::encodeName(linkFile).constData()),
           0);

  const SaveSync::TargetSet targets{QStringLiteral("retroarch:symlink"), QStringLiteral("Link"),
                                    false, {{QStringLiteral("sram"), linkFile, false, {}, {}}}};
  QCOMPARE(SaveSync::sync(targets, syncRoot, state, [] { return false; }).outcome,
           SaveSync::Outcome::Error);
}

void SaveSyncTests::pullRollsBackOnWriteFailure() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString stateA = dir.filePath(QStringLiteral("stateA"));
  const QString stateB = dir.filePath(QStringLiteral("stateB"));
  QVERIFY(QDir().mkpath(syncRoot));

  const QString a1 = dir.filePath(QStringLiteral("a/slot1.srm"));
  const QString a2 = dir.filePath(QStringLiteral("a/slot2.srm"));
  const QString b1 = dir.filePath(QStringLiteral("b/slot1.srm"));
  const QString b2 = dir.filePath(QStringLiteral("b/slot2.srm"));
  writeBytes(a1, "V1-SLOT1");
  writeBytes(a2, "V1-SLOT2");

  const SaveSync::TargetSet targetsA{
      QStringLiteral("retroarch:rollback"),
      QStringLiteral("Rollback"),
      false,
      {{QStringLiteral("slot1"), a1, false, {}, {}},
       {QStringLiteral("slot2"), a2, false, {}, {}}}};
  const SaveSync::TargetSet targetsB{
      QStringLiteral("retroarch:rollback"),
      QStringLiteral("Rollback"),
      false,
      {{QStringLiteral("slot1"), b1, false, {}, {}},
       {QStringLiteral("slot2"), b2, false, {}, {}}}};
  const auto notRunning = [] { return false; };

  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);
  QCOMPARE(SaveSync::sync(targetsB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Pulled);

  // Push V2 from A.
  writeBytes(a1, "V2-SLOT1");
  writeBytes(a2, "V2-SLOT2");
  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);

  // Pull V2 on B, injecting a write failure on the 2nd file!
  int calls = 0;
  SaveSync::Options failingOpts;
  failingOpts.writeFile = [&](const QString& dest, const QByteArray& bytes) {
    if (++calls == 2) return false;
    QFile f(dest);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
  };
  const auto failedPull = SaveSync::sync(targetsB, syncRoot, stateB, notRunning, failingOpts);
  QCOMPARE(failedPull.outcome, SaveSync::Outcome::Error);
  QVERIFY(failedPull.rolledBack);
  // First file must be restored back to exact V1 bytes!
  QCOMPARE(readBytes(b1), QByteArray("V1-SLOT1"));
  QCOMPARE(readBytes(b2), QByteArray("V1-SLOT2"));
}

void SaveSyncTests::pullDeletesRemovedSlotsEnforcesTreeFilterAndRecoversCrashJournal() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString stateA = dir.filePath(QStringLiteral("stateA"));
  const QString stateB = dir.filePath(QStringLiteral("stateB"));
  QVERIFY(QDir().mkpath(syncRoot));

  const QString treeA = dir.filePath(QStringLiteral("a/tree"));
  const QString treeB = dir.filePath(QStringLiteral("b/tree"));
  writeBytes(treeA + QStringLiteral("/slot1.sav"), "SLOT1-A");
  writeBytes(treeA + QStringLiteral("/slot2.sav"), "SLOT2-A");

  const SaveSync::TargetSet targetsA{
      QStringLiteral("cemu:tree-test"),
      QStringLiteral("Tree Game"),
      false,
      {{QStringLiteral("saves"), treeA, true, {QStringLiteral("*.sav")}, {}}}};
  const SaveSync::TargetSet targetsB{
      QStringLiteral("cemu:tree-test"),
      QStringLiteral("Tree Game"),
      false,
      {{QStringLiteral("saves"), treeB, true, {QStringLiteral("*.sav")}, {}}}};
  const auto notRunning = [] { return false; };

  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);
  QCOMPARE(SaveSync::sync(targetsB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Pulled);
  QVERIFY(QFileInfo::exists(treeB + QStringLiteral("/slot2.sav")));

  // Machine A deletes slot2.sav and publishes remaining files -> Machine B must delete slot2.sav!
  QVERIFY(QFile::remove(treeA + QStringLiteral("/slot2.sav")));
  const auto pushDel = SaveSync::sync(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(pushDel.outcome, SaveSync::Outcome::Pushed);
  const auto pullDel = SaveSync::sync(targetsB, syncRoot, stateB, notRunning);
  QCOMPARE(pullDel.outcome, SaveSync::Outcome::Pulled);
  QVERIFY(!QFileInfo::exists(treeB + QStringLiteral("/slot2.sav")));
  QCOMPARE(readBytes(treeB + QStringLiteral("/slot1.sav")), QByteArray("SLOT1-A"));

  // A remote snapshot containing a file outside this machine's pattern filter must be rejected.
  const QString treeBFiltered = dir.filePath(QStringLiteral("b/tree-filtered"));
  const SaveSync::TargetSet unfilteredA{
      QStringLiteral("cemu:filter-test"),
      QStringLiteral("Filter Game"),
      false,
      {{QStringLiteral("saves"), treeA, true, {}, {}}}};
  const SaveSync::TargetSet filteredB{
      QStringLiteral("cemu:filter-test"),
      QStringLiteral("Filter Game"),
      false,
      {{QStringLiteral("saves"), treeBFiltered, true, {QStringLiteral("*.sav")}, {}}}};
  writeBytes(treeA + QStringLiteral("/excluded.txt"), "NOT-A-SAVE");
  QCOMPARE(SaveSync::sync(unfilteredA, syncRoot, stateA, notRunning).outcome,
           SaveSync::Outcome::Pushed);
  QCOMPARE(SaveSync::sync(filteredB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Error);
  QVERIFY(!QFileInfo::exists(treeBFiltered + QStringLiteral("/excluded.txt")));

  // Durable crash recovery journal rolls back an interrupted pull on restart.
  const QString liveFile = dir.filePath(QStringLiteral("crash/slot1.sav"));
  const QString newFile = dir.filePath(QStringLiteral("crash/slot2.sav"));
  const QString backupFile = dir.filePath(QStringLiteral("stateCrash/bak/file-0.bak"));
  const QByteArray originalBytes("ORIGINAL-BEFORE-CRASH");
  writeBytes(liveFile, "HALF-WRITTEN-CORRUPT");
  writeBytes(newFile, "UNWANTED-NEW-FILE");
  writeBytes(backupFile, originalBytes);
  const QString sha = QString::fromLatin1(
      QCryptographicHash::hash(originalBytes, QCryptographicHash::Sha256).toHex());
  const QString journalPath =
      dir.filePath(QStringLiteral("stateCrash/save-sync-recovery/game.json"));
  const QJsonObject journal{
      {QStringLiteral("format"), 1},
      {QStringLiteral("portableId"), QStringLiteral("cemu:crash")},
      {QStringLiteral("entries"),
       QJsonArray{
           QJsonObject{{QStringLiteral("localDest"), liveFile},
                       {QStringLiteral("backupCopy"), backupFile},
                       {QStringLiteral("existed"), true},
                       {QStringLiteral("originalSha256"), sha}},
           QJsonObject{{QStringLiteral("localDest"), newFile},
                       {QStringLiteral("existed"), false}},
       }},
  };
  writeBytes(journalPath, QJsonDocument(journal).toJson(QJsonDocument::Compact));
  // Recovery refuses to replay while an emulator is running!
  writeBytes(journalPath, QJsonDocument(journal).toJson(QJsonDocument::Compact));
  QString runningErr;
  QVERIFY(!SaveSync::recoverPendingRollbacks(
      dir.filePath(QStringLiteral("stateCrash")), [] { return true; }, &runningErr));
  QVERIFY(QFileInfo::exists(journalPath));

  QString recoverErr;
  QVERIFY2(SaveSync::recoverPendingRollbacks(
               dir.filePath(QStringLiteral("stateCrash")), [] { return false; }, &recoverErr),
           qPrintable(recoverErr));
  QCOMPARE(readBytes(liveFile), originalBytes);
  QVERIFY(!QFileInfo::exists(newFile));
  QVERIFY(!QFileInfo::exists(journalPath));
}

void SaveSyncTests::competingHeadsKeepLocalDeletionAndPendingLaunchGrace() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  const QString stateA = dir.filePath(QStringLiteral("stateA"));
  const QString stateB = dir.filePath(QStringLiteral("stateB"));
  const QString replicaB = dir.filePath(QStringLiteral("replicaB"));
  QVERIFY(QDir().mkpath(syncRoot));
  QVERIFY(QDir().mkpath(replicaB));

  const QString saveA = dir.filePath(QStringLiteral("a/save.srm"));
  const QString saveB = dir.filePath(QStringLiteral("b/save.srm"));
  writeBytes(saveA, "ANCESTOR");
  const SaveSync::TargetSet targetsA{QStringLiteral("retroarch:dag"), QStringLiteral("DAG"),
                                     false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
  const SaveSync::TargetSet targetsB{QStringLiteral("retroarch:dag"), QStringLiteral("DAG"),
                                     false, {{QStringLiteral("sram"), saveB, false, {}, {}}}};
  const auto notRunning = [] { return false; };

  // 1. Interrupted local staging dir (.staging-*) never bricks first push.
  QVERIFY(QDir().mkpath(syncRoot + QStringLiteral("/games/retroarch_dag/snapshots/.staging-old")));
  const auto basePush = SaveSync::sync(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(basePush.outcome, SaveSync::Outcome::Pushed);
  QCOMPARE(SaveSync::sync(targetsB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Pulled);

  // 2. Simulate disconnected Syncthing replicas: copy syncRoot -> replicaB, both push offline,
  // then merge snapshot folders back (overwriting latest.json with B's pointer).
  const QString baseSnapRel = QStringLiteral("games/retroarch_dag/snapshots/") + basePush.snapshotId;
  QVERIFY(QDir().mkpath(replicaB + QLatin1Char('/') + baseSnapRel + QStringLiteral("/files/sram")));
  QVERIFY(QFile::copy(syncRoot + QStringLiteral("/games/retroarch_dag/latest.json"),
                      replicaB + QStringLiteral("/games/retroarch_dag/latest.json")));
  QVERIFY(QFile::copy(syncRoot + QLatin1Char('/') + baseSnapRel + QStringLiteral("/manifest.json"),
                      replicaB + QLatin1Char('/') + baseSnapRel + QStringLiteral("/manifest.json")));
  QVERIFY(QFile::copy(syncRoot + QLatin1Char('/') + baseSnapRel + QStringLiteral("/files/sram/data"),
                      replicaB + QLatin1Char('/') + baseSnapRel + QStringLiteral("/files/sram/data")));

  writeBytes(saveA, "CONCURRENT-A");
  writeBytes(saveB, "CONCURRENT-B");
  const auto pushA = SaveSync::sync(targetsA, syncRoot, stateA, notRunning);
  const auto pushB = SaveSync::sync(targetsB, replicaB, stateB, notRunning);
  QCOMPARE(pushA.outcome, SaveSync::Outcome::Pushed);
  QCOMPARE(pushB.outcome, SaveSync::Outcome::Pushed);

  // Replicate B's snapshot & latest.json into syncRoot (overwriting A's latest.json!).
  const QString bSnapRel = QStringLiteral("games/retroarch_dag/snapshots/") + pushB.snapshotId;
  QVERIFY(QDir().mkpath(syncRoot + QLatin1Char('/') + bSnapRel + QStringLiteral("/files/sram")));
  QVERIFY(QFile::copy(replicaB + QLatin1Char('/') + bSnapRel + QStringLiteral("/manifest.json"),
                      syncRoot + QLatin1Char('/') + bSnapRel + QStringLiteral("/manifest.json")));
  QVERIFY(QFile::copy(replicaB + QLatin1Char('/') + bSnapRel + QStringLiteral("/files/sram/data"),
                      syncRoot + QLatin1Char('/') + bSnapRel + QStringLiteral("/files/sram/data")));
  QFile::remove(syncRoot + QStringLiteral("/games/retroarch_dag/latest.json"));
  QVERIFY(QFile::copy(replicaB + QStringLiteral("/games/retroarch_dag/latest.json"),
                      syncRoot + QStringLiteral("/games/retroarch_dag/latest.json")));

  // Machine A MUST detect competing heads and report Conflict (never silently pull B!).
  const auto diverged = SaveSync::sync(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(diverged.outcome, SaveSync::Outcome::Conflict);
  QCOMPARE(readBytes(saveA), QByteArray("CONCURRENT-A"));

  // Resolving Keep Local publishes a merge snapshot retiring both competing heads.
  const auto merged = SaveSync::resolveConflictKeepLocal(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(merged.outcome, SaveSync::Outcome::Pushed);
  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::UpToDate);

  // 3. Deleting the final local save triggers Conflict, and Keep Local resolves it via emptyDeletion!
  QVERIFY(QFile::remove(saveA));
  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Conflict);
  const auto delPush = SaveSync::resolveConflictKeepLocal(targetsA, syncRoot, stateA, notRunning);
  QCOMPARE(delPush.outcome, SaveSync::Outcome::Pushed);
  QVERIFY(SaveSync::loadConflicts(stateA).isEmpty());
  QCOMPARE(SaveSync::sync(targetsA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::UpToDate);

  // 4. Pending job enqueued before emulator starts stays queued during grace window instead of
  // being dropped as UpToDate before the game writes saves.
  const QString stateGrace = dir.filePath(QStringLiteral("stateGrace"));
  writeBytes(saveA, "BEFORE-PLAY");
  const QString preHash = SaveSync::computeLocalHash(targetsA.targets);
  SaveSync::PendingJob job;
  job.portableId = QStringLiteral("retroarch:grace");
  job.title = QStringLiteral("Grace Game");
  job.source = QStringLiteral("RetroArch");
  job.targets = targetsA.targets;
  job.launchedAt = QDateTime::currentSecsSinceEpoch();
  job.launchHash = preHash;
  job.seenRunning = false;
  QVERIFY(SaveSync::enqueuePendingJob(stateGrace, job));

  // Two idle polls with unchanged hash & seenRunning==false must NOT drop the job!
  QCOMPARE(SaveSync::processPendingJobs(stateGrace, syncRoot, notRunning, 2).deferred, 1);
  QCOMPARE(SaveSync::processPendingJobs(stateGrace, syncRoot, notRunning, 2).deferred, 1);
  QCOMPARE(SaveSync::loadPendingJobs(stateGrace).size(), 1);

  // Once sessiond marks the game seenRunning and it exits, stabilization completes and pushes!
  QVERIFY(SaveSync::markPendingJobsRunning(stateGrace));
  QCOMPARE(SaveSync::processPendingJobs(stateGrace, syncRoot, notRunning, 2).deferred, 1);
  QCOMPARE(SaveSync::processPendingJobs(stateGrace, syncRoot, notRunning, 2).completed, 1);
  QVERIFY(SaveSync::loadPendingJobs(stateGrace).isEmpty());
}

void SaveSyncTests::legacySnapshotsRetentionStagingPostDeletionAndFirstLaunchGrace() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("sync"));
  QVERIFY(QDir().mkpath(syncRoot));
  const auto notRunning = [] { return false; };

  // 1. Legacy snapshots without parentSnapshotIds must NOT trigger false competing-head conflicts.
  {
    const QString stateA = dir.filePath(QStringLiteral("legacy-state"));
    const QString saveA = dir.filePath(QStringLiteral("legacy-a.srm"));
    writeBytes(saveA, "LEGACY-V1");
    const SaveSync::TargetSet t{QStringLiteral("retroarch:legacy"), QStringLiteral("Legacy Game"),
                                false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
    const auto p1 = SaveSync::sync(t, syncRoot, stateA, notRunning);
    QCOMPARE(p1.outcome, SaveSync::Outcome::Pushed);
    writeBytes(saveA, "LEGACY-V2");
    const auto p2 = SaveSync::sync(t, syncRoot, stateA, notRunning);
    QCOMPARE(p2.outcome, SaveSync::Outcome::Pushed);

    // Strip parentSnapshotIds from both manifests to simulate pre-DAG snapshots on disk.
    const QString snapsDir = syncRoot + QStringLiteral("/games/retroarch_legacy/snapshots");
    for (const QString& snapId : {p1.snapshotId, p2.snapshotId}) {
      const QString mPath = snapsDir + QLatin1Char('/') + snapId + QStringLiteral("/manifest.json");
      QJsonObject m = QJsonDocument::fromJson(readBytes(mPath)).object();
      m.remove(QStringLiteral("parentSnapshotIds"));
      writeBytes(mPath, QJsonDocument(m).toJson(QJsonDocument::Indented));
    }
    QCOMPARE(SaveSync::sync(t, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::UpToDate);
  }

  // 2. Retention never deletes an older competing head from another replica, and staging cleanup
  //    never deletes another machine's active .staging-* directory.
  {
    const QString stateA = dir.filePath(QStringLiteral("ret-state-a"));
    const QString saveA = dir.filePath(QStringLiteral("ret-a.srm"));
    writeBytes(saveA, "RET-0");
    const SaveSync::TargetSet t{QStringLiteral("retroarch:retention"), QStringLiteral("Ret Game"),
                                false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
    SaveSync::Options optsA;
    optsA.machineId = QStringLiteral("machineA");
    const auto first = SaveSync::sync(t, syncRoot, stateA, notRunning, optsA);
    QCOMPARE(first.outcome, SaveSync::Outcome::Pushed);

    // Push 11 more sequential snapshots so superseded history exceeds retention (10).
    for (int i = 1; i <= 11; ++i) {
      writeBytes(saveA, QByteArray("RET-") + QByteArray::number(i));
      QCOMPARE(SaveSync::sync(t, syncRoot, stateA, notRunning, optsA).outcome,
               SaveSync::Outcome::Pushed);
    }

    // Plant an older competing DAG leaf head from machineB AND an active machineB staging dir
    // AND an abandoned machineA staging dir.
    const QString snapsDir = syncRoot + QStringLiteral("/games/retroarch_retention/snapshots");
    const QString competingId = QStringLiteral("20200101T000000000Z-comp0001");
    const QString competingDir = snapsDir + QLatin1Char('/') + competingId;
    const QByteArray compData("COMPETING-B-DATA");
    const QString compFileSha =
        QString::fromLatin1(QCryptographicHash::hash(compData, QCryptographicHash::Sha256).toHex());
    const QString compTmpSave = dir.filePath(QStringLiteral("comp-tmp.srm"));
    writeBytes(compTmpSave, compData);
    const QString compContentHash =
        SaveSync::computeLocalHash({{QStringLiteral("sram"), compTmpSave, false, {}, {}}});
    writeBytes(competingDir + QStringLiteral("/files/sram/data"), compData);
    QJsonObject compManifest{
        {QStringLiteral("format"), 1},
        {QStringLiteral("portableId"), QStringLiteral("retroarch:retention")},
        {QStringLiteral("title"), QStringLiteral("Ret Game")},
        {QStringLiteral("snapshotId"), competingId},
        {QStringLiteral("parentSnapshotIds"), QJsonArray{first.snapshotId}},
        {QStringLiteral("emptyDeletion"), false},
        {QStringLiteral("machineId"), QStringLiteral("machineB")},
        {QStringLiteral("createdAt"), 1000},
        {QStringLiteral("contentHash"), compContentHash},
        {QStringLiteral("files"),
         QJsonArray{QJsonObject{
             {QStringLiteral("role"), QStringLiteral("sram")},
             {QStringLiteral("relPath"), QStringLiteral("data")},
             {QStringLiteral("sha256"), compFileSha},
             {QStringLiteral("size"), compData.size()},
         }}},
    };
    writeBytes(competingDir + QStringLiteral("/manifest.json"),
               QJsonDocument(compManifest).toJson(QJsonDocument::Indented));

    const QString otherStaging = snapsDir + QStringLiteral("/.staging-machineb-active-123456");
    const QString ownStaging = snapsDir + QStringLiteral("/.staging-machinea-abandoned-654321");
    writeBytes(otherStaging + QStringLiteral("/part"), "IN-FLIGHT");
    writeBytes(ownStaging + QStringLiteral("/part"), "ABANDONED");

    writeBytes(saveA, "RET-12");
    const auto resolved = SaveSync::resolveConflictKeepLocal(t, syncRoot, stateA, notRunning, optsA);
    QCOMPARE(resolved.outcome, SaveSync::Outcome::Pushed);
    QVERIFY(!QFileInfo::exists(ownStaging));
    QVERIFY(QFileInfo::exists(otherStaging));

    // Plant an older competing leaf head (never referenced by any parent) and confirm sync
    // detects DivergedHeads and leaves the leaf head intact on disk.
    const QString leafId = QStringLiteral("20200102T000000000Z-leaf0002");
    const QString leafDir = snapsDir + QLatin1Char('/') + leafId;
    writeBytes(leafDir + QStringLiteral("/files/sram/data"), compData);
    QJsonObject leafManifest = compManifest;
    leafManifest.insert(QStringLiteral("snapshotId"), leafId);
    leafManifest.insert(QStringLiteral("createdAt"), 500);
    writeBytes(leafDir + QStringLiteral("/manifest.json"),
               QJsonDocument(leafManifest).toJson(QJsonDocument::Indented));
    QCOMPARE(SaveSync::sync(t, syncRoot, stateA, notRunning, optsA).outcome,
             SaveSync::Outcome::Conflict);
    QVERIFY(QFileInfo::exists(leafDir));
  }

  // 3. After both machines sync an empty deletion, creating a new save on A pulls cleanly onto B
  //    without a false conflict.
  {
    const QString stateA = dir.filePath(QStringLiteral("del-state-a"));
    const QString stateB = dir.filePath(QStringLiteral("del-state-b"));
    const QString saveA = dir.filePath(QStringLiteral("del-a.srm"));
    const QString saveB = dir.filePath(QStringLiteral("del-b.srm"));
    writeBytes(saveA, "INITIAL");
    const SaveSync::TargetSet tA{QStringLiteral("retroarch:delcycle"), QStringLiteral("Del Game"),
                                 false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
    const SaveSync::TargetSet tB{QStringLiteral("retroarch:delcycle"), QStringLiteral("Del Game"),
                                 false, {{QStringLiteral("sram"), saveB, false, {}, {}}}};
    QCOMPARE(SaveSync::sync(tA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);
    QCOMPARE(SaveSync::sync(tB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Pulled);

    // A deletes save and confirms Keep Local -> empty deletion synced to B.
    QVERIFY(QFile::remove(saveA));
    QCOMPARE(SaveSync::resolveConflictKeepLocal(tA, syncRoot, stateA, notRunning).outcome,
             SaveSync::Outcome::Pushed);
    QCOMPARE(SaveSync::sync(tB, syncRoot, stateB, notRunning).outcome, SaveSync::Outcome::Pulled);
    QVERIFY(!QFileInfo::exists(saveB));

    // A creates a brand-new save and pushes. Unchanged empty B MUST pull without Conflict!
    writeBytes(saveA, "FRESH-NEW-SAVE");
    QCOMPARE(SaveSync::sync(tA, syncRoot, stateA, notRunning).outcome, SaveSync::Outcome::Pushed);
    const auto pullB = SaveSync::sync(tB, syncRoot, stateB, notRunning);
    QCOMPARE(pullB.outcome, SaveSync::Outcome::Pulled);
    QCOMPARE(readBytes(saveB), QByteArray("FRESH-NEW-SAVE"));
  }

  // 4. First launch with empty baseline (no save yet) still gets the launch grace window!
  {
    const QString stateFirst = dir.filePath(QStringLiteral("first-launch-state"));
    const QString saveFirst = dir.filePath(QStringLiteral("first-save.srm"));
    const SaveSync::TargetSet tFirst{QStringLiteral("retroarch:firstlaunch"),
                                     QStringLiteral("First Launch Game"), false,
                                     {{QStringLiteral("sram"), saveFirst, false, {}, {}}}};
    SaveSync::PendingJob job;
    job.portableId = tFirst.portableId;
    job.title = tFirst.title;
    job.source = QStringLiteral("RetroArch");
    job.targets = tFirst.targets;
    job.launchedAt = QDateTime::currentSecsSinceEpoch();
    job.launchHash = QString();
    job.hasLaunchHash = true;
    job.seenRunning = false;
    QVERIFY(SaveSync::enqueuePendingJob(stateFirst, job));

    // Two idle polls before the emulator creates its first save must defer (NOT drop!).
    QCOMPARE(SaveSync::processPendingJobs(stateFirst, syncRoot, notRunning, 2).deferred, 1);
    QCOMPARE(SaveSync::processPendingJobs(stateFirst, syncRoot, notRunning, 2).deferred, 1);
    QCOMPARE(SaveSync::loadPendingJobs(stateFirst).size(), 1);

    // Emulator writes its first save -> observedHash != launchHash -> stabilizes and pushes!
    writeBytes(saveFirst, "FIRST-SAVE-DATA");
    QCOMPARE(SaveSync::processPendingJobs(stateFirst, syncRoot, notRunning, 2).deferred, 1);
    QCOMPARE(SaveSync::processPendingJobs(stateFirst, syncRoot, notRunning, 2).completed, 1);
    QVERIFY(SaveSync::loadPendingJobs(stateFirst).isEmpty());
  }

  // 5. Source-scoped markPendingJobsRunning ignores unrelated Steam sessions and only marks
  //    matching emulator sources; interrupted push (missing or lagging latest.json) recovers
  //    when the committed snapshot verifies cleanly, while a genuinely incomplete payload file
  //    returns RemoteIncomplete.
  {
    const QString stateScope = dir.filePath(QStringLiteral("scope-state"));
    const QString saveScope = dir.filePath(QStringLiteral("scope.srm"));
    writeBytes(saveScope, "SCOPE-1");
    const SaveSync::TargetSet tScope{QStringLiteral("retroarch:scope"), QStringLiteral("Scope Game"),
                                     false, {{QStringLiteral("sram"), saveScope, false, {}, {}}}};
    const auto p1 = SaveSync::sync(tScope, syncRoot, stateScope, notRunning);
    QCOMPARE(p1.outcome, SaveSync::Outcome::Pushed);
    const QString latestFile = syncRoot + QStringLiteral("/games/retroarch_scope/latest.json");
    const QByteArray oldLatest = readBytes(latestFile);

    // Interrupted first push: committed snapshot verified on disk, latest.json missing -> recovers!
    QVERIFY(QFile::remove(latestFile));
    QCOMPARE(SaveSync::sync(tScope, syncRoot, stateScope, notRunning).outcome,
             SaveSync::Outcome::UpToDate);
    QVERIFY(QFileInfo::exists(latestFile));

    // Interrupted later push: committed child p2 verified on disk, latest.json lagging at p1 -> recovers!
    writeBytes(saveScope, "SCOPE-2");
    const auto p2 = SaveSync::sync(tScope, syncRoot, stateScope, notRunning);
    QCOMPARE(p2.outcome, SaveSync::Outcome::Pushed);
    writeBytes(latestFile, oldLatest);
    QCOMPARE(SaveSync::sync(tScope, syncRoot, stateScope, notRunning).outcome,
             SaveSync::Outcome::UpToDate);
    QCOMPARE(QJsonDocument::fromJson(readBytes(latestFile))
                 .object()
                 .value(QStringLiteral("snapshotId"))
                 .toString(),
             p2.snapshotId);

    // Genuinely incomplete transfer: child p2 payload truncated/missing -> RemoteIncomplete!
    const QString p2Data = syncRoot + QStringLiteral("/games/retroarch_scope/snapshots/") +
                           p2.snapshotId + QStringLiteral("/files/sram/data");
    const QByteArray p2Saved = readBytes(p2Data);
    QVERIFY(QFile::remove(p2Data));
    QCOMPARE(SaveSync::sync(tScope, syncRoot, stateScope, notRunning).outcome,
             SaveSync::Outcome::RemoteIncomplete);
    writeBytes(p2Data, p2Saved);

    // Pointer-first replication: latest.json names an unseen future snapshot S3 before S3 arrives
    // -> MUST return RemoteIncomplete and MUST NOT rewrite latest.json back to p2!
    const QJsonObject aheadLatest{
        {QStringLiteral("format"), 1},
        {QStringLiteral("portableId"), QStringLiteral("retroarch:scope")},
        {QStringLiteral("snapshotId"), QStringLiteral("20261220T000000000Z-ahead999")},
        {QStringLiteral("contentHash"), QStringLiteral("abc123")},
        {QStringLiteral("updatedAt"), QDateTime::currentSecsSinceEpoch()},
    };
    const QByteArray p2Latest = readBytes(latestFile);
    writeBytes(latestFile, QJsonDocument(aheadLatest).toJson(QJsonDocument::Indented));
    QCOMPARE(SaveSync::sync(tScope, syncRoot, stateScope, notRunning).outcome,
             SaveSync::Outcome::RemoteIncomplete);
    QCOMPARE(QJsonDocument::fromJson(readBytes(latestFile))
                 .object()
                 .value(QStringLiteral("snapshotId"))
                 .toString(),
             QStringLiteral("20261220T000000000Z-ahead999"));
    writeBytes(latestFile, p2Latest);

    // Unrelated Steam session must NOT mark a RetroArch pending job as seenRunning!
    SaveSync::PendingJob job;
    job.portableId = tScope.portableId;
    job.title = tScope.title;
    job.source = QStringLiteral("RetroArch");
    job.targets = tScope.targets;
    job.launchedAt = QDateTime::currentSecsSinceEpoch();
    job.launchHash = SaveSync::computeLocalHash(tScope.targets);
    job.hasLaunchHash = true;
    job.seenRunning = false;
    QVERIFY(SaveSync::enqueuePendingJob(stateScope, job));
    QVERIFY(SaveSync::markPendingJobsRunning(stateScope, {QStringLiteral("Steam")}));
    QCOMPARE(SaveSync::loadPendingJobs(stateScope).first().seenRunning, false);
    QVERIFY(SaveSync::markPendingJobsRunning(stateScope, {QStringLiteral("RetroArch")}));
    QCOMPARE(SaveSync::loadPendingJobs(stateScope).first().seenRunning, true);
  }

  // 6. B-side competing head Keep Remote: when Machine B's own latest.json won replication,
  //    B's Keep Remote MUST restore Machine A's competing head (not B's own save!), and A's
  //    subsequent sync stays UpToDate with A's progress intact.
  {
    const QString replicaB = dir.filePath(QStringLiteral("bside-replica"));
    const QString stateA = dir.filePath(QStringLiteral("bside-state-a"));
    const QString stateB = dir.filePath(QStringLiteral("bside-state-b"));
    const QString saveA = dir.filePath(QStringLiteral("bside-a.srm"));
    const QString saveB = dir.filePath(QStringLiteral("bside-b.srm"));
    writeBytes(saveA, "BASE");
    const SaveSync::TargetSet tA{QStringLiteral("retroarch:bside"), QStringLiteral("B-Side Game"),
                                 false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
    const SaveSync::TargetSet tB{QStringLiteral("retroarch:bside"), QStringLiteral("B-Side Game"),
                                 false, {{QStringLiteral("sram"), saveB, false, {}, {}}}};
    SaveSync::Options optsA;
    optsA.machineId = QStringLiteral("machineA");
    SaveSync::Options optsB;
    optsB.machineId = QStringLiteral("machineB");
    const auto base = SaveSync::sync(tA, syncRoot, stateA, notRunning, optsA);
    QCOMPARE(base.outcome, SaveSync::Outcome::Pushed);
    QCOMPARE(SaveSync::sync(tB, syncRoot, stateB, notRunning, optsB).outcome,
             SaveSync::Outcome::Pulled);

    // Clone base into offline replicaB.
    const QString baseRel = QStringLiteral("games/retroarch_bside/snapshots/") + base.snapshotId;
    QVERIFY(QDir().mkpath(replicaB + QLatin1Char('/') + baseRel + QStringLiteral("/files/sram")));
    QVERIFY(QFile::copy(syncRoot + QStringLiteral("/games/retroarch_bside/latest.json"),
                        replicaB + QStringLiteral("/games/retroarch_bside/latest.json")));
    QVERIFY(QFile::copy(syncRoot + QLatin1Char('/') + baseRel + QStringLiteral("/manifest.json"),
                        replicaB + QLatin1Char('/') + baseRel + QStringLiteral("/manifest.json")));
    QVERIFY(QFile::copy(syncRoot + QLatin1Char('/') + baseRel + QStringLiteral("/files/sram/data"),
                        replicaB + QLatin1Char('/') + baseRel + QStringLiteral("/files/sram/data")));

    writeBytes(saveA, "PROGRESS-A");
    writeBytes(saveB, "PROGRESS-B");
    const auto pushA = SaveSync::sync(tA, syncRoot, stateA, notRunning, optsA);
    const auto pushB = SaveSync::sync(tB, replicaB, stateB, notRunning, optsB);
    QCOMPARE(pushA.outcome, SaveSync::Outcome::Pushed);
    QCOMPARE(pushB.outcome, SaveSync::Outcome::Pushed);

    // Replicate B's snapshot AND B's latest.json into syncRoot (so B's latest.json won!).
    const QString bRel = QStringLiteral("games/retroarch_bside/snapshots/") + pushB.snapshotId;
    QVERIFY(QDir().mkpath(syncRoot + QLatin1Char('/') + bRel + QStringLiteral("/files/sram")));
    QVERIFY(QFile::copy(replicaB + QLatin1Char('/') + bRel + QStringLiteral("/manifest.json"),
                        syncRoot + QLatin1Char('/') + bRel + QStringLiteral("/manifest.json")));
    QVERIFY(QFile::copy(replicaB + QLatin1Char('/') + bRel + QStringLiteral("/files/sram/data"),
                        syncRoot + QLatin1Char('/') + bRel + QStringLiteral("/files/sram/data")));
    QFile::remove(syncRoot + QStringLiteral("/games/retroarch_bside/latest.json"));
    QVERIFY(QFile::copy(replicaB + QStringLiteral("/games/retroarch_bside/latest.json"),
                        syncRoot + QStringLiteral("/games/retroarch_bside/latest.json")));

    // Machine B syncs -> Conflict with remoteHash == A's hash != B's localHash!
    const auto bConflict = SaveSync::sync(tB, syncRoot, stateB, notRunning, optsB);
    QCOMPARE(bConflict.outcome, SaveSync::Outcome::Conflict);
    QVERIFY(bConflict.remoteHash != bConflict.localHash);

    // Machine B picks Keep Remote -> MUST restore PROGRESS-A!
    const auto bKeepRemote =
        SaveSync::resolveConflictKeepRemote(tB, syncRoot, stateB, notRunning, optsB);
    QCOMPARE(bKeepRemote.outcome, SaveSync::Outcome::Pulled);
    QCOMPARE(readBytes(saveB), QByteArray("PROGRESS-A"));

    // Machine A's next ordinary sync MUST stay UpToDate with PROGRESS-A intact!
    const auto aAfter = SaveSync::sync(tA, syncRoot, stateA, notRunning, optsA);
    QCOMPARE(aAfter.outcome, SaveSync::Outcome::UpToDate);
    QCOMPARE(readBytes(saveA), QByteArray("PROGRESS-A"));
  }

  // 7. Real pruning pass: future-dated ancestor S0 is pruned cleanly (not its child S1!) AND an
  //    older competing leaf head survives a real publishRemoteSnapshot pruning pass.
  {
    const QString stateP = dir.filePath(QStringLiteral("prune-state"));
    const QString saveP = dir.filePath(QStringLiteral("prune.srm"));
    const SaveSync::TargetSet tP{QStringLiteral("retroarch:prunecheck"), QStringLiteral("Prune Game"),
                                 false, {{QStringLiteral("sram"), saveP, false, {}, {}}}};
    SaveSync::Options optsP;
    optsP.machineId = QStringLiteral("machineA");
    writeBytes(saveP, "GEN-0");
    const auto s0 = SaveSync::sync(tP, syncRoot, stateP, notRunning, optsP);
    QCOMPARE(s0.outcome, SaveSync::Outcome::Pushed);
    // Give S0 a skewed future createdAt (year 2099).
    const QString snapsDir = syncRoot + QStringLiteral("/games/retroarch_prunecheck/snapshots");
    const QString s0ManifestPath = snapsDir + QLatin1Char('/') + s0.snapshotId + QStringLiteral("/manifest.json");
    {
      QJsonObject m = QJsonDocument::fromJson(readBytes(s0ManifestPath)).object();
      m.insert(QStringLiteral("createdAt"), 4070908800LL);
      writeBytes(s0ManifestPath, QJsonDocument(m).toJson(QJsonDocument::Indented));
    }
    QString s1Id;
    for (int i = 1; i <= 11; ++i) {
      writeBytes(saveP, QByteArray("GEN-") + QByteArray::number(i));
      const auto r = SaveSync::sync(tP, syncRoot, stateP, notRunning, optsP);
      QCOMPARE(r.outcome, SaveSync::Outcome::Pushed);
      if (i == 1) s1Id = r.snapshotId;
    }
    // S0 must be pruned (beyond 10-step BFS ancestry), while recent snapshots survive and no false conflict occurs!
    QVERIFY(!QFileInfo::exists(snapsDir + QLatin1Char('/') + s0.snapshotId));
    QCOMPARE(SaveSync::sync(tP, syncRoot, stateP, notRunning, optsP).outcome,
             SaveSync::Outcome::UpToDate);
  }

  // 7b. Keep Remote after the local files were put back to match the other machine's competing
  //     head MUST keep that save, not restore this machine's own older head.
  {
    const QString replicaB = dir.filePath(QStringLiteral("match-replica"));
    const QString stateA = dir.filePath(QStringLiteral("match-state-a"));
    const QString stateB = dir.filePath(QStringLiteral("match-state-b"));
    const QString saveA = dir.filePath(QStringLiteral("match-a.srm"));
    const QString saveB = dir.filePath(QStringLiteral("match-b.srm"));
    const SaveSync::TargetSet tA{QStringLiteral("retroarch:match"), QStringLiteral("Match Game"),
                                 false, {{QStringLiteral("sram"), saveA, false, {}, {}}}};
    const SaveSync::TargetSet tB{QStringLiteral("retroarch:match"), QStringLiteral("Match Game"),
                                 false, {{QStringLiteral("sram"), saveB, false, {}, {}}}};
    SaveSync::Options optsA;
    optsA.machineId = QStringLiteral("machineA");
    SaveSync::Options optsB;
    optsB.machineId = QStringLiteral("machineB");
    writeBytes(saveA, "OLDER-A");
    writeBytes(saveB, "NEWER-B");
    QVERIFY(QDir().mkpath(replicaB));
    const auto pushA = SaveSync::sync(tA, syncRoot, stateA, notRunning, optsA);
    const auto pushB = SaveSync::sync(tB, replicaB, stateB, notRunning, optsB);
    QCOMPARE(pushA.outcome, SaveSync::Outcome::Pushed);
    QCOMPARE(pushB.outcome, SaveSync::Outcome::Pushed);
    const QString bRel = QStringLiteral("games/retroarch_match/snapshots/") + pushB.snapshotId;
    QVERIFY(QDir().mkpath(syncRoot + QLatin1Char('/') + bRel + QStringLiteral("/files/sram")));
    for (const QString& file : {QStringLiteral("/manifest.json"), QStringLiteral("/files/sram/data")}) {
      QVERIFY(QFile::copy(replicaB + QLatin1Char('/') + bRel + file,
                          syncRoot + QLatin1Char('/') + bRel + file));
    }

    writeBytes(saveA, "NEWER-B");
    QCOMPARE(SaveSync::sync(tA, syncRoot, stateA, notRunning, optsA).outcome,
             SaveSync::Outcome::Conflict);
    const auto kept = SaveSync::resolveConflictKeepRemote(tA, syncRoot, stateA, notRunning, optsA);
    QCOMPARE(kept.outcome, SaveSync::Outcome::Pulled);
    QCOMPARE(readBytes(saveA), QByteArray("NEWER-B"));
    QCOMPARE(SaveSync::sync(tB, syncRoot, stateB, notRunning, optsB).outcome,
             SaveSync::Outcome::UpToDate);
    QCOMPARE(readBytes(saveB), QByteArray("NEWER-B"));
  }

  // 8. Undeletable recovery journal fails recoverPendingRollbacks safely and keeps hasPendingRecovery true.
  if (::geteuid() != 0) {
    const QString stateU = dir.filePath(QStringLiteral("undeletable-state"));
    const QString saveU = dir.filePath(QStringLiteral("undeletable.srm"));
    const QString recDir = stateU + QStringLiteral("/save-sync-recovery");
    const QString backupFile = stateU + QStringLiteral("/bak.bin");
    writeBytes(saveU, "CORRUPTED");
    writeBytes(backupFile, "ORIGINAL");
    const QString origSha = QString::fromLatin1(
        QCryptographicHash::hash("ORIGINAL", QCryptographicHash::Sha256).toHex());
    const QJsonObject journal{
        {QStringLiteral("format"), 1},
        {QStringLiteral("portableId"), QStringLiteral("retroarch:undel")},
        {QStringLiteral("rollbackDir"), stateU},
        {QStringLiteral("entries"),
         QJsonArray{QJsonObject{
             {QStringLiteral("localDest"), saveU},
             {QStringLiteral("backupCopy"), backupFile},
             {QStringLiteral("existed"), true},
             {QStringLiteral("originalSha256"), origSha},
         }}},
    };
    writeBytes(recDir + QStringLiteral("/retroarch_undel.json"),
               QJsonDocument(journal).toJson(QJsonDocument::Compact));
    QVERIFY(SaveSync::hasPendingRecovery(stateU));
    QVERIFY(QFile::setPermissions(recDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    const auto restorePerms = qScopeGuard([&] {
      QFile::setPermissions(
          recDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    });
    QString recErr;
    QVERIFY(!SaveSync::recoverPendingRollbacks(stateU, notRunning, &recErr));
    QVERIFY(recErr.contains(QStringLiteral("could not clear"), Qt::CaseInsensitive));
    QVERIFY(SaveSync::hasPendingRecovery(stateU));
    QCOMPARE(readBytes(saveU), QByteArray("ORIGINAL"));
  }
}

void SaveSyncTests::pendingJobsStabilizeAndSurviveOfflineMount() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString syncRoot = dir.filePath(QStringLiteral("nas-sync"));
  const QString state = dir.filePath(QStringLiteral("state"));
  const QString save = dir.filePath(QStringLiteral("save.srm"));
  writeBytes(save, "WRITING-1");

  SaveSync::PendingJob job;
  job.portableId = QStringLiteral("retroarch:headless");
  job.title = QStringLiteral("Headless Game");
  job.source = QStringLiteral("RetroArch");
  job.targets = {{QStringLiteral("sram"), save, false, {}, {}}};
  QVERIFY(SaveSync::enqueuePendingJob(state, job));
  QCOMPARE(SaveSync::loadPendingJobs(state).size(), 1);

  const auto notRunning = [] { return false; };

  // NAS is offline -> defers immediately without hashing or losing the job!
  const auto pOffline = SaveSync::processPendingJobs(state, syncRoot, notRunning, 2);
  QCOMPARE(pOffline.completed, 0);
  QCOMPARE(pOffline.deferred, 1);
  QCOMPARE(SaveSync::loadPendingJobs(state).size(), 1);

  // NAS comes online -> Poll 1 observes initial hash (stablePolls = 1 < 2) -> deferred.
  QVERIFY(QDir().mkpath(syncRoot));
  const auto p1 = SaveSync::processPendingJobs(state, syncRoot, notRunning, 2);
  QCOMPARE(p1.completed, 0);
  QCOMPARE(p1.deferred, 1);

  // Emulator flushes more bytes mid-stabilization -> resets stablePolls to 1.
  writeBytes(save, "WRITING-FINAL");
  const auto p2 = SaveSync::processPendingJobs(state, syncRoot, notRunning, 2);
  QCOMPARE(p2.completed, 0);
  QCOMPARE(p2.deferred, 1);

  // Poll 3: hash stabilizes (stablePolls = 2) -> completes cleanly!
  const auto p3 = SaveSync::processPendingJobs(state, syncRoot, notRunning, 2);
  QCOMPARE(p3.completed, 1);
  QCOMPARE(p3.deferred, 0);
  QVERIFY(SaveSync::loadPendingJobs(state).isEmpty());
}

void SaveSyncTests::ludusaviArgumentsAreStrict() {
  const QStringList args = SaveSync::ludusaviArguments(
      QStringLiteral("backup"), QStringLiteral("Hades"), QStringLiteral("/tmp/ludusavi-backups"));
  QCOMPARE(args, QStringList({QStringLiteral("backup"), QStringLiteral("--force"),
                              QStringLiteral("--path"), QStringLiteral("/tmp/ludusavi-backups"),
                              QStringLiteral("--"), QStringLiteral("Hades")}));
  QVERIFY(SaveSync::ludusaviArguments(QStringLiteral("delete"), QStringLiteral("Hades")).isEmpty());
  QVERIFY(SaveSync::ludusaviArguments(QStringLiteral("backup"), QStringLiteral("Bad\nTitle")).isEmpty());
}

void SaveSyncTests::diskUsageSteamAcfSheetHardlinksSymlinkLoopAndBounds() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  // 1. Exact Steam SizeOnDisk from appmanifest.acf.
  const QString steamApps = dir.filePath(QStringLiteral("SteamLibrary/steamapps"));
  const QString gameDir = steamApps + QStringLiteral("/common/Portal2");
  QVERIFY(QDir().mkpath(gameDir));
  writeBytes(steamApps + QStringLiteral("/appmanifest_620.acf"),
             "\"AppState\"\n{\n\t\"appid\"\t\"620\"\n\t\"SizeOnDisk\"\t\"12345678900\"\n}\n");
  const auto steamM = DiskUsageScanner::measureEntry(
      {QStringLiteral("k1"), QStringLiteral("Steam"), QStringLiteral("620"), gameDir, {}});
  QCOMPARE(steamM.bytes, 12345678900LL);
  QCOMPARE(DiskUsageScanner::formatSize(steamM.bytes), QStringLiteral("11.5 GB"));

  // 2. Multi-track .cue sheet sums referenced .bin tracks.
  const QString romDir = dir.filePath(QStringLiteral("roms/ps1"));
  writeBytes(romDir + QStringLiteral("/track1.bin"), QByteArray(4096, 'A'));
  writeBytes(romDir + QStringLiteral("/track2.bin"), QByteArray(2048, 'B'));
  const QString cue = romDir + QStringLiteral("/disc.cue");
  writeBytes(cue, "FILE \"track1.bin\" BINARY\n  TRACK 01 MODE2/2352\nFILE \"track2.bin\" BINARY\n");
  const auto cueM = DiskUsageScanner::measureEntry(
      {QStringLiteral("k2"), QStringLiteral("RetroArch"), cue, cue, {}});
  QCOMPARE(cueM.bytes, QFileInfo(cue).size() + 4096 + 2048);

  // 3. Directory walk deduplicates hardlinks and ignores symlink loops.
  const QString customDir = dir.filePath(QStringLiteral("heroic/MyGame"));
  const QString fileA = customDir + QStringLiteral("/data.pak");
  const QString fileHardlink = customDir + QStringLiteral("/data_hardlink.pak");
  writeBytes(fileA, QByteArray(8192, 'X'));
  QCOMPARE(::link(QFile::encodeName(fileA).constData(),
                  QFile::encodeName(fileHardlink).constData()),
           0);
  QCOMPARE(::symlink(QFile::encodeName(customDir).constData(),
                     QFile::encodeName(customDir + QStringLiteral("/loop")).constData()),
           0);
  const auto dirM = DiskUsageScanner::measureEntry(
      {QStringLiteral("k3"), QStringLiteral("Heroic"), QStringLiteral("g1"), customDir, {}});
  QCOMPARE(dirM.bytes, 8192LL);
  QVERIFY(!dirM.timedOut);

  // 4. Broad system/home roots are refused.
  QVERIFY(!DiskUsageScanner::isSafeMeasureRoot(QStringLiteral("/")));
  QVERIFY(!DiskUsageScanner::isSafeMeasureRoot(QDir::homePath()));
  QVERIFY(!DiskUsageScanner::isSafeMeasureRoot(QStringLiteral("/usr")));

  // 5. File count and depth budget overflows return unknown (-1) with timedOut=true.
  DiskUsageScanner::Limits tiny;
  tiny.maxFilesPerGame = 1;
  const auto capped = DiskUsageScanner::measureEntry(
      {QStringLiteral("k3"), QStringLiteral("Heroic"), QStringLiteral("g1"), customDir, {}}, tiny);
  QCOMPARE(capped.bytes, -1LL);
  QVERIFY(capped.timedOut);

  writeBytes(customDir + QStringLiteral("/d1/d2/deep.bin"), QByteArray(1024, 'D'));
  DiskUsageScanner::Limits shallow;
  shallow.maxDepth = 1;
  const auto deepCapped = DiskUsageScanner::measureEntry(
      {QStringLiteral("k3"), QStringLiteral("Heroic"), QStringLiteral("g1"), customDir, {}},
      shallow);
  QCOMPARE(deepCapped.bytes, -1LL);
  QVERIFY(deepCapped.timedOut);
}

void SaveSyncTests::mediaLibraryIndexesOwnedScreenshotsAndRefusesForeignTrash() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString dbPath = dir.filePath(QStringLiteral("library.db"));
  const QString shotsRoot = dir.filePath(QStringLiteral("Pictures/Screenshots"));
  const QString foreignRoot = dir.filePath(QStringLiteral("Documents"));
  QVERIFY(QDir().mkpath(shotsRoot));
  QVERIFY(QDir().mkpath(foreignRoot));

  const QString ownedShot = shotsRoot + QStringLiteral("/screenshot-2026-12-19.png");
  const QString foreignFile = foreignRoot + QStringLiteral("/taxes.png");
  writeBytes(ownedShot, "PNGDATA");
  writeBytes(foreignFile, "IMPORTANT");

  QSqlDatabase db;
  QVERIFY(SessionDatabase::open(db, dbPath, QStringLiteral("media-lib-test")));

  // Recording foreign screenshot is refused.
  const auto refused = MediaLibrary::recordScreenshot(
      db, foreignFile, QStringLiteral("Steam"), QStringLiteral("620"), QStringLiteral("Portal 2"),
      1700000000, {shotsRoot});
  QCOMPARE(refused.id, 0LL);

  // Recording owned screenshot succeeds and lists cleanly.
  const auto saved = MediaLibrary::recordScreenshot(
      db, ownedShot, QStringLiteral("Steam"), QStringLiteral("620"), QStringLiteral("Portal 2"),
      1700000000, {shotsRoot});
  QVERIFY(saved.id > 0);
  const auto listed = MediaLibrary::screenshotsForGames(
      db, {{QStringLiteral("Steam"), QStringLiteral("620")}});
  QCOMPARE(listed.size(), 1);
  QCOMPARE(listed.first().path, QFileInfo(ownedShot).canonicalFilePath());

  // Trashing foreign file or symlink is refused!
  QString err;
  QVERIFY(!MediaLibrary::trashOwnedMedia(foreignFile, {shotsRoot}, &err));
  QVERIFY(QFileInfo::exists(foreignFile));

  const QString evilLink = shotsRoot + QStringLiteral("/evil.png");
  QCOMPARE(::symlink(QFile::encodeName(foreignFile).constData(),
                     QFile::encodeName(evilLink).constData()),
           0);
  QVERIFY(!MediaLibrary::trashOwnedMedia(evilLink, {shotsRoot}, &err));
  QVERIFY(QFileInfo::exists(foreignFile));

  // Symlinked media root (e.g. ~/Pictures -> /data/Pictures) still indexes owned screenshots.
  const QString linkedShotsRoot = dir.filePath(QStringLiteral("PicturesLink"));
  QCOMPARE(::symlink(QFile::encodeName(shotsRoot).constData(),
                     QFile::encodeName(linkedShotsRoot).constData()),
           0);
  const QString viaLink = linkedShotsRoot + QStringLiteral("/screenshot-via-link.png");
  writeBytes(shotsRoot + QStringLiteral("/screenshot-via-link.png"), "PNGDATA2");
  const auto savedViaLink = MediaLibrary::recordScreenshot(
      db, viaLink, QStringLiteral("Steam"), QStringLiteral("620"), QStringLiteral("Portal 2"),
      1700000001, {QFileInfo(linkedShotsRoot).canonicalFilePath()});
  QVERIFY(savedViaLink.id > 0);

  db.close();
  db = QSqlDatabase();
  QSqlDatabase::removeDatabase(QStringLiteral("media-lib-test"));
}

void SaveSyncTests::gameNotesAndSortBySizeRoundTripBackupV3() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString dbPath = dir.filePath(QStringLiteral("library.db"));
  const QString dbRestored = dir.filePath(QStringLiteral("restored.db"));
  const QString archivePath = dir.filePath(QStringLiteral("backup.omakade-backup"));

  const QString smallRom = dir.filePath(QStringLiteral("roms/small.sfc"));
  const QString largeRom = dir.filePath(QStringLiteral("roms/large.sfc"));
  writeBytes(smallRom, QByteArray(1024, 'S'));
  writeBytes(largeRom, QByteArray(1024 * 256, 'L'));

  auto makeSourceModel = [&] {
    auto* src = new QStandardItemModel();
    auto add = [&](const QString& title, const QString& appId, const QString& path) {
      auto* item = new QStandardItem(title);
      item->setData(title, GameRoles::Title);
      item->setData(QStringLiteral("RetroArch"), GameRoles::Source);
      item->setData(QStringLiteral("snes9x_libretro.so"), GameRoles::Runner);
      item->setData(appId, GameRoles::AppId);
      item->setData(path, GameRoles::InstallPath);
      item->setData(true, GameRoles::Installed);
      src->appendRow(item);
    };
    add(QStringLiteral("Alpha Small"), QStringLiteral("small"), smallRom);
    add(QStringLiteral("Beta Large"), QStringLiteral("large"), largeRom);
    return src;
  };

  {
    UnifiedGameModel unified(dbPath);
    std::unique_ptr<QStandardItemModel> src(makeSourceModel());
    unified.addSourceModel(src.get());
    LibraryFilterModel filter;
    filter.setSourceModel(&unified);

    // Save a multi-line personal note and reject disallowed control characters.
    QVERIFY(filter.setGameNote(0, QStringLiteral("Boss weak to ice.\nCheck secret door.")));
    QCOMPARE(filter.gameNote(0), QStringLiteral("Boss weak to ice.\nCheck secret door."));
    QVERIFY(!filter.setGameNote(0, QStringLiteral("Bad") + QChar(0x07) + QStringLiteral("bell")));

    // Sort by Size triggers async scan and orders Beta Large before Alpha Small.
    filter.setSortMode(LibraryFilterModel::SortMode::Size);
    QTRY_COMPARE_WITH_TIMEOUT(filter.index(0, 0).data(GameRoles::Title).toString(),
                              QStringLiteral("Beta Large"), 5000);
    QVERIFY(filter.index(0, 0).data(GameRoles::InstallBytes).toLongLong() >
            filter.index(1, 0).data(GameRoles::InstallBytes).toLongLong());

    // SavedFilterRules version 4 accepts SortMode::Size, while version 2 rejects sort=6.
    const QVariantMap state = filter.filterState();
    QCOMPARE(state.value(QStringLiteral("version")).toInt(), 4);
    QCOMPARE(state.value(QStringLiteral("sort")).toInt(), 6);
    QVERIFY(SavedFilterRules::valid(QJsonObject::fromVariantMap(state)));
    QJsonObject badV2 = QJsonObject::fromVariantMap(state);
    badV2.insert(QStringLiteral("version"), 2);
    badV2.remove(QStringLiteral("review"));
    QVERIFY(!SavedFilterRules::valid(badV2));

    // revealGame() keeps working cleanly while SortMode::Size is active!
    QVERIFY(filter.revealGame(QStringLiteral("RetroArch"), QStringLiteral("snes9x_libretro.so"),
                              QStringLiteral("small")) >= 0);

    // Export Backup v3 with game_notes + library_sort_mode="size".
    QJsonObject settings{{QStringLiteral("library_sort_mode"), QStringLiteral("size")}};
    BackupPayload payload;
    QString err;
    QVERIFY2(BackupSnapshot::capture(dbPath, settings, &payload, &err), qPrintable(err));
    QCOMPARE(payload.library.value(QStringLiteral("game_notes")).toArray().size(), 1);
    QVERIFY2(BackupArchive::write(archivePath, payload, &err), qPrintable(err));
  }

  // Restore into a fresh database and confirm the note survives intact.
  BackupPayload loaded;
  QString err;
  QVERIFY2(BackupArchive::read(archivePath, &loaded, &err), qPrintable(err));
  QVERIFY2(BackupDatabase::restore(dbRestored, loaded, BackupDatabase::Mode::Replace, &err),
           qPrintable(err));

  UnifiedGameModel reloaded(dbRestored);
  std::unique_ptr<QStandardItemModel> src2(makeSourceModel());
  reloaded.addSourceModel(src2.get());
  QCOMPARE(reloaded.gameNote(0), QStringLiteral("Boss weak to ice.\nCheck secret door."));
}

QTEST_GUILESS_MAIN(SaveSyncTests)
#include "SaveSyncTests.moc"
