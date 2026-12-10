#include "app/AppSettings.h"
#include "backup/BackupArchive.h"
#include "guide/ResidentGuide.h"
#include "launch/GameLauncher.h"
#include "library/GameRoles.h"
#include "library/GameStopService.h"
#include "library/LauncherGameModel.h"
#include "library/UnifiedGameModel.h"
#include "sources/epic/EpicLauncherScanner.h"
#include "tracking/EpicGames.h"
#include "tracking/GameStop.h"
#include "tracking/GameWindowTagger.h"
#include "tracking/ProcFs.h"
#include "tracking/ProcessMatcher.h"
#include "tracking/SessionDatabase.h"
#include "tracking/SessionRecorder.h"
#include "tracking/SteamInstalls.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <sys/stat.h>

// Fixtures are written by hand from a redacted capture of launcher 0.128.0: the ids below are
// A Short Hike's public catalog ids, and nothing here came from a real account.
namespace {
constexpr auto kNamespace = "fd0183d33a5a40ff8cd4a6ebb52f6ace";
constexpr auto kItem = "018230f620e34503926e5c76525a8fd1";
constexpr auto kApp = "d6407c9e6fd54cb492b8c6635480d792";
constexpr auto kSentinel = "SENTINEL-7f3a9c";

QByteArray record(const QString& installationId, const QString& appName, const QString& dir,
                  bool complete, const QString& extra = {}) {
  QString line = QStringLiteral(
                     R"({"installationId":"%1","complete":%2,"dir":"%3","platform":"Windows",)"
                     R"("namespace":"ns-%4","itemId":"item-%4","artifactId":"%4","tags":[""],)"
                     R"(%5"sidecar":{"revision":0},"launchCommand":"","launchExecutable":"Game.exe",)"
                     R"("writtenAt":"2026-12-08T01:08:07Z"})")
                     .arg(installationId, complete ? "true" : "false", dir, appName,
                          complete ? QStringLiteral(R"("version":"1.0",)")
                                   : QStringLiteral(R"("pendingVersion":"1.0",)"));
  if (!extra.isEmpty()) line.replace(QStringLiteral(R"("sidecar")"), extra + R"(,"sidecar")");
  return line.toUtf8() + '\n';
}

QByteArray header() { return R"({"version":1,"writtenAt":"2026-12-08T01:08:04Z","entries":0})" "\n"; }

void write(const QString& path, const QByteArray& contents) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(file.write(contents), contents.size());
}

ProcessSnapshot process(qint64 pid, qint64 start, const QStringList& arguments,
                        const QString& winePrefix) {
  return ProcessSnapshot{.pid = pid, .procStart = start, .comm = {}, .arguments = arguments,
                         .exePath = {}, .winePrefix = winePrefix, .flatpakAppId = {},
                         .steamAppId = {}};
}

// The game's own arguments as the launcher passes them, with a stand-in login code.
QStringList gameArguments(const QString& program, const QString& appName) {
  return {program,
          QStringLiteral("-eglv2"),
          QStringLiteral("-AUTH_LOGIN=unused"),
          QStringLiteral("-AUTH_PASSWORD=%1").arg(kSentinel),
          QStringLiteral("-AUTH_TYPE=exchangecode"),
          QStringLiteral("-epicapp=%1").arg(appName),
          QStringLiteral("-epicenv=Prod"),
          QStringLiteral("-EpicPortal"),
          QStringLiteral("-epicusername=%1").arg(kSentinel),
          QStringLiteral("-epicsandboxid=%1").arg(kNamespace)};
}

QStringList messages;
void captureMessage(QtMsgType, const QMessageLogContext&, const QString& message) {
  messages.append(message);
}
} // namespace

class EpicLauncherTests final : public QObject {
  Q_OBJECT

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

  void registryKeepsTheLastFinishedRecordOfEachInstall() {
    QByteArray contents = header();
    // An install writes an unfinished record, then a finished one for the same id.
    contents += record("A", "Alpha", "/games/Alpha", false);
    contents += record("A", "Alpha", "/games/Alpha", true);
    // A finished install that was later reinstalled somewhere else.
    contents += record("B", "Beta", "/games/Beta-old", true);
    contents += record("B", "Beta", "/games/Beta", true);
    // Still downloading: only a pending version.
    contents += record("C", "Pending", "/games/Pending", false);
    contents += record("D", "Addon", "/games/Addon", true, R"("parentInstallationId":"A")");
    contents += record("E", "Asset", "/games/Asset", true, R"("isFab":true)");
    contents += record("F", "Preload", "/games/Preload", true, R"("preload":true)");
    contents += record("G", "bad:id", "/games/Bad", true);
    contents += record("H", "Relative", "games/Relative", true);
    // A record for a base game that says it is not an add-on keeps it.
    contents += record("I", "Gamma", "/games/Gamma", true,
                       R"("parentInstallationId":"","isFab":false,"preload":false)");
    // The launcher was writing the next record when it stopped.
    contents += R"({"installationId":"J","complete":tr)";
    QStringList warnings;
    const auto installs = EpicLauncherScanner::parseInstallations(contents, &warnings);
    QCOMPARE(installs.size(), 3);
    QCOMPARE(installs.at(0).appName, QStringLiteral("Alpha"));
    QCOMPARE(installs.at(0).directory, QStringLiteral("/games/Alpha"));
    QCOMPARE(installs.at(1).appName, QStringLiteral("Beta"));
    QCOMPARE(installs.at(1).directory, QStringLiteral("/games/Beta"));
    QCOMPARE(installs.at(1).nameSpace, QStringLiteral("ns-Beta"));
    QCOMPARE(installs.at(1).itemId, QStringLiteral("item-Beta"));
    QCOMPARE(installs.at(2).appName, QStringLiteral("Gamma"));
    // The torn last line is expected and quiet; the two invalid records are not.
    QCOMPARE(warnings.size(), 2);

    // A broken line that is not the last one is reported.
    QByteArray broken = header() + "{not json\n" + record("A", "Alpha", "/games/Alpha", true);
    warnings.clear();
    QCOMPARE(EpicLauncherScanner::parseInstallations(broken, &warnings).size(), 1);
    QCOMPARE(warnings.size(), 1);
    QVERIFY(warnings.first().contains(QStringLiteral("line 2")));
  }

  void scanTitlesGamesFromTheLaunchersCaches() {
    QTemporaryDir directory;
    const QString root = directory.path() + "/com.epicgames.eglv2";
    const QString games = directory.path() + "/Games";
    for (const QString& folder : {"AShortHike", "Second", "Third"})
      QVERIFY(QDir().mkpath(games + "/" + folder));
    QByteArray registry = header();
    registry += QStringLiteral(
                    R"({"installationId":"80970D0ED08B0947A016420B6075808E","complete":true,)"
                    R"("dir":"%1/AShortHike","platform":"Windows","namespace":"%2","itemId":"%3",)"
                    R"("artifactId":"%4","version":"1.10.1_patched_Windows","tags":[""]})")
                    .arg(games, kNamespace, kItem, kApp)
                    .toUtf8() +
                "\n";
    registry += record("2", "Second", games + "/Second", true);
    registry += record("3", "Third", games + "/Third", true);
    registry += record("4", "Gone", games + "/Gone", true);
    write(root + "/installations.jsonl", registry);
    write(root + "/cache/prod/catalog-cache.json",
          QStringLiteral(R"({"items":{"%1":{"item":{"id":"%1","namespace":"%2","title":"A Short Hike",)"
                         R"("keyImages":[{"type":"DieselGameBox","md5":"614ee8b90f19e64c5a04f7e6a5939880"},)"
                         R"({"type":"DieselGameBoxTall","md5":"cd5bb99336010e748745f1b33f45670d"},)"
                         R"({"type":"Thumbnail","md5":"../../etc/passwd"}]},)"
                         R"("expiresAt":1,"cachedAt":1}},"schemaVersion":1,"locale":"en"})")
              .arg(kItem, kNamespace)
              .toUtf8());
    // The launcher downloaded the portrait art; the wide one is not in its cache yet.
    const QString images = directory.path() + "/cache/com.epicgames.eglv2/images";
    write(images + "/cd5bb99336010e748745f1b33f45670d.jpg", "jpeg");
    write(root + "/cache/prod/account/0123/library-cache.json",
          R"({"items":[{"appId":{"namespaceId":"ns-Second","itemId":"item-Second","appName":"Second"},)"
          R"("recordType":"APPLICATION","title":"The Second Game","owned":true}],"schemaVersion":3})");

    const LauncherScanResult result =
        EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = {}, .imageCache = images});
    QVERIFY(!result.incomplete);
    QCOMPARE(result.roots, QStringList{root});
    // The install whose folder is gone is not listed.
    QCOMPARE(result.games.size(), 3);
    QCOMPARE(result.games.at(0).gameId, QString::fromLatin1(kApp));
    QCOMPARE(result.games.at(0).title, QStringLiteral("A Short Hike"));
    QCOMPARE(result.games.at(0).path, games + "/AShortHike");
    QCOMPARE(result.games.at(0).serial,
             QStringLiteral("%1:%2:%3").arg(kNamespace, kItem, kApp));
    QCOMPARE(result.games.at(0).subtitle, EpicGames::kSource);
    QCOMPARE(result.games.at(0).coverPath, images + "/cd5bb99336010e748745f1b33f45670d.jpg");
    QVERIFY(result.games.at(0).heroPath.isEmpty());
    QVERIFY(result.games.at(1).coverPath.isEmpty());
    QCOMPARE(result.games.at(1).title, QStringLiteral("The Second Game"));
    // With neither cache naming it, the folder does.
    QCOMPARE(result.games.at(2).title, QStringLiteral("Third"));
  }

  void scanReportsWhatItCouldNotRead() {
    QTemporaryDir directory;
    const QString root = directory.path() + "/com.epicgames.eglv2";
    // Not installed at all.
    LauncherScanResult result = EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = {}, .imageCache = {}});
    QVERIFY(result.roots.isEmpty());
    QVERIFY(result.games.isEmpty());
    // The launcher is installed but has never run.
    result = EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = "/usr/bin/EpicGamesLauncher", .imageCache = {}});
    QCOMPARE(result.roots, QStringList{"/usr/bin/EpicGamesLauncher"});
    QVERIFY(!result.incomplete);
    // It has run but installed nothing yet.
    QVERIFY(QDir().mkpath(root));
    result = EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = {}, .imageCache = {}});
    QCOMPARE(result.roots, QStringList{root});
    QVERIFY(result.games.isEmpty());
    QVERIFY(!result.incomplete);
    // A registry larger than the cap keeps the cached library.
    QFile registry(root + "/installations.jsonl");
    QVERIFY(registry.open(QIODevice::WriteOnly));
    QVERIFY(registry.resize(EpicLauncherScanner::kMaxRegistryBytes + 1));
    registry.close();
    result = EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = {}, .imageCache = {}});
    QVERIFY(result.incomplete);
    QVERIFY(result.games.isEmpty());
    // So does one with more lines than the scanner reads.
    write(root + "/installations.jsonl",
          QByteArray(EpicLauncherScanner::kMaxRegistryLines + 1, '\n'));
    result = EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = {}, .imageCache = {}});
    QVERIFY(result.incomplete);
  }

  void launchLinksTakeOnlyValidIds() {
    QCOMPARE(EpicLauncherScanner::launchUri(QStringLiteral("%1:%2:%3").arg(kNamespace, kItem, kApp)),
             QStringLiteral("com.epicgames.launcher://apps/") + kNamespace + "%3A" + kItem + "%3A" +
                 kApp + "?action=launch&silent=true");
    QCOMPARE(EpicLauncherScanner::launchUri(QStringLiteral("Fortnite")),
             QStringLiteral("com.epicgames.launcher://apps/Fortnite?action=launch&silent=true"));
    for (const QString& bad :
         {QString{}, QStringLiteral("a:b"), QStringLiteral("a:b:c:d"), QStringLiteral("a::c"),
          QStringLiteral("Fort nite"), QStringLiteral("x?action=uninstall"), QStringLiteral("x&y"),
          QStringLiteral("x%3Ay"), QStringLiteral(".."), QStringLiteral("a/b"),
          QStringLiteral("a:b:c\n")})
      QVERIFY2(EpicLauncherScanner::launchUri(bad).isEmpty(), qPrintable(bad));

    const LaunchCommand play =
        GameLauncher::epicCommand("/usr/bin/EpicGamesLauncher", QStringLiteral("Fortnite"));
    QCOMPARE(play.program, QStringLiteral("/usr/bin/EpicGamesLauncher"));
    QCOMPARE(play.arguments,
             QStringList{"com.epicgames.launcher://apps/Fortnite?action=launch&silent=true"});
    const LaunchCommand manage = GameLauncher::epicCommand("/usr/bin/EpicGamesLauncher");
    QVERIFY(manage.isValid());
    QVERIFY(manage.arguments.isEmpty());
    QVERIFY(!GameLauncher::epicCommand("EpicGamesLauncher", "Fortnite").isValid());
    QVERIFY(!GameLauncher::epicCommand("/usr/bin/EpicGamesLauncher", "a b").isValid());
  }

  void recorderMatchesTheGameInItsOwnPrefix() {
    QTemporaryDir directory;
    const QString compat = directory.path() + "/eglv2/compat/compatdata";
    const QString prefix = compat + "/" + kApp + "/pfx";
    QVERIFY(QDir().mkpath(prefix));
    QVERIFY(QDir().mkpath(compat + "/Other/pfx"));
    QVERIFY(QDir().mkpath(directory.path() + "/heroic/" + kApp + "/pfx"));
    const QString install = "/data/EpicGames/AShortHike";
    const QHash<QString, QString> games{{kApp, install}, {"Other", "/data/EpicGames/Other"}};
    const QString exe = "Z:\\data\\EpicGames\\AShortHike\\AShortHike.exe";
    const QVector<ProcessSnapshot> processes{
        // Proton's runner script and steam.exe carry the same arguments but are not the game.
        process(10, 90, gameArguments("python3", kApp), {}),
        process(11, 91, gameArguments("c:\\windows\\system32\\steam.exe", kApp), prefix + "/"),
        process(12, 92, {"/opt/GE-Proton/files/bin/wineserver"}, prefix + "/"),
        // Wine's accessibility helper runs in the prefix with no app of its own.
        process(13, 93, {"\\\\?\\Z:\\opt\\GE-Proton\\files\\share\\xalia\\xalia.exe"}, prefix + "/"),
        // The prefix carries a trailing slash, as the launcher writes it.
        process(15, 95, gameArguments(exe, kApp), prefix + "/"),
        process(16, 96, {"Z:\\data\\EpicGames\\AShortHike\\UnityCrashHandler32.exe"}, prefix + "/"),
        // The same app run by another launcher, in its own prefix, is not this one's.
        process(20, 80, gameArguments(exe, kApp), directory.path() + "/heroic/" + kApp + "/pfx"),
        // An app the library does not list.
        process(21, 81, gameArguments("Z:\\x\\Unknown.exe", "Unknown"), compat + "/Unknown/pfx"),
        // An app running in another app's prefix.
        process(22, 82, gameArguments("Z:\\x\\Other.exe", "Other"), prefix),
        // No argument at all.
        process(23, 83, {"Z:\\x\\Other.exe"}, compat + "/Other/pfx")};
    const auto matches = ProcessMatcher::matchEpicGames(processes, games, compat);
    QCOMPARE(matches.size(), 1);
    QCOMPARE(matches.first().pid, qint64(15));
    QCOMPARE(matches.first().procStart, qint64(95));
    QCOMPARE(matches.first().gamePath, install);
    QCOMPARE(matches.first().emulator, EpicGames::kSource);
    QVERIFY(matches.first().handsOver);
    // The oldest program of the game stands for it.
    auto earlier = processes;
    earlier.append(process(14, 94, gameArguments("Z:\\data\\EpicGames\\AShortHike\\Launcher.exe", kApp),
                           prefix));
    QCOMPARE(ProcessMatcher::matchEpicGames(earlier, games, compat).first().pid, qint64(14));
    QVERIFY(ProcessMatcher::matchEpicGames(processes, {}, compat).isEmpty());

    QCOMPARE(EpicGames::appArgument({"x", "-EpicApp=Fortnite"}), QStringLiteral("Fortnite"));
    QVERIFY(EpicGames::appArgument({"x", "-epicapp=../x"}).isEmpty());
    QVERIFY(EpicGames::appArgument({"x", "-epicapplication=Fortnite"}).isEmpty());
  }

  // The game's arguments hold the account's login code. A whole recorded session, from the
  // process list through the stop plan, must not let it reach a log, the database or the
  // session it publishes.
  void loginCodeNeverLeavesTheProcessList() {
    QTemporaryDir directory;
    const QString compat = directory.path() + "/eglv2/compat/compatdata";
    const QString prefix = compat + "/" + kApp + "/pfx";
    QVERIFY(QDir().mkpath(prefix));
    const QString install = "/data/EpicGames/AShortHike";
    const QVector<ProcessSnapshot> processes{
        process(15, 95, gameArguments("Z:\\data\\EpicGames\\AShortHike\\AShortHike.exe", kApp),
                prefix + "/")};
    messages.clear();
    const QtMessageHandler previous = qInstallMessageHandler(captureMessage);
    const QString name = QUuid::createUuid().toString();
    const QString databasePath = directory.path() + "/library.sqlite3";
    QStringList published;
    QStringList stopLines;
    {
      QSqlDatabase database;
      QVERIFY(SessionDatabase::open(database, databasePath, name));
      qint64 nowMs = 0;
      SessionRecorder recorder(database, [&nowMs] { return nowMs; });
      recorder.setFlushIntervalMs(1);
      const auto matches = ProcessMatcher::matchEpicGames(processes, {{kApp, install}}, compat);
      QCOMPARE(matches.size(), 1);
      for (const SessionMatch& match : matches)
        published << match.emulator << match.gamePath << match.rescanSource;
      recorder.sync(matches, 1000);
      nowMs += 90000;
      recorder.sync(matches, 1090);
      for (const auto& active : recorder.activeSessions())
        published << active.emulator << active.gamePath;
      QCOMPARE(recorder.activeCount(), 1);
      recorder.sync({}, 1095);
      QCOMPARE(recorder.activeCount(), 0);

      GameStop::GameIdentity identity = GameStopService::identityFor(
          {{"source", EpicGames::kSource}, {"appId", kApp}, {"title", "A Short Hike"},
           {"installPath", install}});
      identity.winePrefixes = {prefix};
      const GameStop::Plan plan = GameStop::plan(identity, processes, {});
      stopLines = GameStop::describe(plan) + plan.notes;
      for (const auto& skipped : plan.skipped) stopLines << skipped.detail << skipped.comm;

      // Every value of every table the recorder wrote.
      QSqlQuery tables(database);
      QVERIFY(tables.exec("SELECT name FROM sqlite_master WHERE type = 'table'"));
      QStringList names;
      while (tables.next()) names << tables.value(0).toString();
      int rows = 0;
      for (const QString& table : names) {
        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral("SELECT * FROM \"%1\"").arg(table)));
        while (query.next()) {
          ++rows;
          for (int column = 0; column < query.record().count(); ++column)
            QVERIFY2(!query.value(column).toString().contains(kSentinel), qPrintable(table));
        }
      }
      QVERIFY(rows > 0);
      QSqlQuery session(database);
      QVERIFY(session.exec("SELECT game_path, source FROM play_sessions"));
      QVERIFY(session.next());
      QCOMPARE(session.value(0).toString(), install);
      QCOMPARE(session.value(1).toString(), EpicGames::kSource);
    }
    QSqlDatabase::removeDatabase(name);
    qInstallMessageHandler(previous);
    QVERIFY(!stopLines.isEmpty());
    for (const QString& line : messages + published + stopLines)
      QVERIFY2(!line.contains(kSentinel), qPrintable(line));
    // Nothing on disk beside the database holds it either, such as the recovery journal.
    QDirIterator files(directory.path(), QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
      QFile file(files.next());
      QVERIFY(file.open(QIODevice::ReadOnly));
      QVERIFY2(!file.readAll().contains(kSentinel), qPrintable(file.fileName()));
    }
  }

  void stoppingTargetsTheGamesOwnPrefix() {
    const GameStop::GameIdentity identity = GameStopService::identityFor(
        {{"source", EpicGames::kSource}, {"appId", kApp}, {"installPath", "/data/EpicGames/AShortHike"},
         {"launchTarget", QStringLiteral("%1:%2:%3").arg(kNamespace, kItem, kApp)}});
    QCOMPARE(identity.winePrefixes,
             QStringList{EpicGames::dataRoot() + "/compat/compatdata/" + kApp + "/pfx"});
    // An id that cannot be a folder name gives no prefix to close.
    QVERIFY(GameStopService::identityFor({{"source", EpicGames::kSource}, {"appId", "../x"}})
                .winePrefixes.isEmpty());
  }

  void launcherWindowsAreNeverTheGame() {
    // comm is cut to 15 characters; the executable keeps its full name. Game Mode and the
    // window tagger share this list.
    const auto named = [](const QString& comm, const QString& exe) {
      ProcessSnapshot process;
      process.comm = comm;
      process.exePath = exe;
      return ProcFs::isLauncherProcess(process);
    };
    QVERIFY(named("EpicGamesLaunch", "/usr/lib/epic-games-launcher/EpicGamesLauncher"));
    QVERIFY(named("WebKitWebProces", "/usr/lib/webkit2gtk-4.1/WebKitWebProcess"));
    QVERIFY(named("WebKitNetworkPr", "/usr/lib/webkit2gtk-4.1/WebKitNetworkProcess"));
    QVERIFY(named("steam", "/usr/lib/steam/steam"));
    QVERIFY(!named("AShortHike.exe", "/opt/GE-Proton/files/bin/wine-preloader"));
    // Omarchy tags the game's steam_proton window itself; the tagger leaves Epic alone.
    QVERIFY(!GameWindowTagger::taggedSource(EpicGames::kSource));
  }

  void modelCachesGamesAndTheRecorderReadsThem() {
    QTemporaryDir directory;
    const QString databasePath = directory.path() + "/omakade.sqlite3";
    const LauncherGameRecord game{.gameId = kApp, .title = "A Short Hike", .system = {},
                                  .subtitle = {}, .path = "/data/EpicGames/AShortHike",
                                  .serial = QStringLiteral("%1:%2:%3").arg(kNamespace, kItem, kApp),
                                  .coverPath = {}, .heroPath = {},
                                  .executable = "/usr/bin/EpicGamesLauncher", .arguments = {},
                                  .directory = {}, .desktopEntry = {}, .link = {}};
    {
      LauncherGameModel model(
          {.source = EpicGames::kSource, .key = "epic", .description = {}, .scan = {}},
          databasePath);
      model.setLaunchTarget([](const LauncherGameRecord& record) { return record.serial; });
      model.applyScan({.games = {game}, .roots = {"/home/me/.local/share/com.epicgames.eglv2"},
                       .warnings = {}, .incomplete = false});
      QCOMPARE(model.rowCount(), 1);
      const QModelIndex row = model.index(0);
      QCOMPARE(model.data(row, GameRoles::Source).toString(), EpicGames::kSource);
      QCOMPARE(model.data(row, GameRoles::AppId).toString(), QString::fromLatin1(kApp));
      // The launch target is the launcher's own id, not a command to run.
      QCOMPARE(model.data(row, GameRoles::LaunchTarget).toString(), game.serial);
      QCOMPARE(model.data(row, GameRoles::InstallPath).toString(), game.path);
    }
    const QString name = QUuid::createUuid().toString();
    {
      QSqlDatabase database = QSqlDatabase::addDatabase("QSQLITE", name);
      database.setDatabaseName(databasePath);
      QVERIFY(database.open());
      const auto games = EpicGames::read(database);
      QVERIFY(games.has_value());
      QCOMPARE(games->value(kApp), game.path);
      // Now Playing and Discord name the session by the library's title, not the folder.
      QCOMPARE(SteamInstalls::sessionTitle(database, EpicGames::kSource, game.path),
               QStringLiteral("A Short Hike"));
      QCOMPARE(SteamInstalls::sessionTitle(database, EpicGames::kSource, "/data/EpicGames/Other"),
               QStringLiteral("Other"));
    }
    QSqlDatabase::removeDatabase(name);
  }

  // A rescan that finds the same games with new details, such as box art the launcher has just
  // downloaded, has to reach the card on screen, or it keeps its placeholder until Omakade
  // restarts. Kyty and native ports share this model.
  void rescanWithNewArtRefreshesTheLibraryCard_data() {
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("key");
    QTest::newRow("epic") << EpicGames::kSource << QStringLiteral("epic");
    QTest::newRow("game vibes") << QStringLiteral("Game Vibes") << QStringLiteral("game_vibes");
  }

  void rescanWithNewArtRefreshesTheLibraryCard() {
    QFETCH(QString, source);
    QFETCH(QString, key);
    QTemporaryDir directory;
    const QString cover = directory.path() + "/cover.jpg";
    write(cover, "jpeg");
    LauncherGameRecord game{.gameId = kApp, .title = "AShortHike", .system = {}, .subtitle = {},
                            .path = "/data/EpicGames/AShortHike", .serial = {}, .coverPath = {},
                            .heroPath = {}, .executable = {}, .arguments = {}, .directory = {},
                            .desktopEntry = {}, .link = {}};
    LauncherGameModel model({.source = source, .key = key, .description = {}, .scan = {}},
                            directory.path() + "/omakade.sqlite3");
    const LauncherScanResult first{.games = {game}, .roots = {directory.path()}, .warnings = {},
                                   .incomplete = false};
    model.applyScan(first);
    UnifiedGameModel unified;
    unified.addSourceModel(&model);
    QCOMPARE(unified.rowCount(), 1);
    QVERIFY(unified.data(unified.index(0), GameRoles::CoverPath).toString().isEmpty());

    QSignalSpy changed(&unified, &QAbstractItemModel::dataChanged);
    QSignalSpy reset(&unified, &QAbstractItemModel::modelReset);
    game.title = "A Short Hike";
    game.subtitle = source;
    game.coverPath = cover;
    LauncherScanResult second = first;
    second.games = {game};
    model.applyScan(second);
    QCOMPARE(unified.rowCount(), 1);
    QCOMPARE(unified.data(unified.index(0), GameRoles::Title).toString(), QStringLiteral("A Short Hike"));
    QCOMPARE(unified.data(unified.index(0), GameRoles::CoverPath).toString(),
             QUrl::fromLocalFile(cover).toString());
    // Views learn about it: the same game keeps its card, refreshed rather than recreated.
    QCOMPARE(reset.count(), 0);
    bool rowRefreshed = false;
    for (const QList<QVariant>& signal : changed) {
      const int top = signal.at(0).toModelIndex().row();
      const int bottom = signal.at(1).toModelIndex().row();
      const QList<int> roles = signal.at(2).value<QList<int>>();
      if (top <= 0 && bottom >= 0 && (roles.isEmpty() || roles.contains(GameRoles::CoverPath)))
        rowRefreshed = true;
    }
    QVERIFY(rowRefreshed);

    // A rescan that changes nothing says nothing, so the grid does not lay itself out again.
    changed.clear();
    model.applyScan(second);
    QCOMPARE(changed.count(), 0);
    QCOMPARE(reset.count(), 0);
  }

  // R1: with the launcher already running, the recorder follows the game's first program, a
  // bootstrap that owns no window and starts the real game. The guide has to find the game's
  // window through the prefix, ahead of any other window, and never pick the launcher.
  void guideFindsTheGameBehindItsBootstrap() {
    const QString prefix = "/home/me/.local/share/com.epicgames.eglv2/compat/compatdata/Sugar/pfx";
    constexpr qint64 launcher = 10, bootstrap = 100, shipping = 101;
    const QVector<ProcessSnapshot> table{
        {.pid = launcher, .procStart = 1, .comm = "EpicGamesLaunch", .arguments = {"EpicGamesLauncher"},
         .exePath = "/usr/lib/epic-games-launcher/EpicGamesLauncher", .winePrefix = {},
         .flatpakAppId = {}, .steamAppId = {}, .parentPid = 1},
        {.pid = bootstrap, .procStart = 50, .comm = "Game.exe", .arguments = {"Z:\\games\\Sugar\\Game.exe"},
         .exePath = "/opt/proton/files/bin/wine-preloader", .winePrefix = prefix + "/",
         .flatpakAppId = {}, .steamAppId = {}, .parentPid = 1},
        {.pid = shipping, .procStart = 51, .comm = "Game-Win64-Shi",
         .arguments = {"Z:\\games\\Sugar\\Game\\Binaries\\Win64\\Game-Win64-Shipping.exe"},
         .exePath = "/opt/proton/files/bin/wine-preloader", .winePrefix = prefix + "/",
         .flatpakAppId = {}, .steamAppId = {}, .parentPid = bootstrap}};
    const auto lookup = [&table](qint64 pid) -> std::optional<ResidentGuide::WindowProcess> {
      for (const auto& process : table)
        if (process.pid == pid && !process.winePrefix.isEmpty())
          return ResidentGuide::WindowProcess{process.procStart, process.arguments.value(0),
                                              process.winePrefix};
      return std::nullopt;
    };
    const auto alive = [&table](qint64 pid, qint64 start) {
      return std::any_of(table.cbegin(), table.cend(), [&](const ProcessSnapshot& process) {
        return process.pid == pid && process.procStart == start;
      });
    };
    const auto isLauncher = [&table](qint64 pid) {
      for (const auto& process : table)
        if (process.pid == pid) return ProcFs::isLauncherProcess(process);
      return false;
    };
    // The launcher's window and the game's, the bootstrap owning none.
    const QJsonArray clients{QJsonObject{{"pid", launcher}}, QJsonObject{{"pid", shipping}}};
    const QVariantMap recorded{{"pid", bootstrap}, {"procStart", 50}, {"source", EpicGames::kSource},
                               {"path", "/games/Sugar"}, {"winePrefix", prefix}};
    // Started from Omakade while the launcher was closed: the launcher is the tracked process.
    const QVariantMap tracked{{"pid", launcher}, {"procStart", 1}, {"source", EpicGames::kSource},
                              {"appId", "Sugar"}, {"winePrefix", prefix}};
    for (const QVariantList& candidates : {QVariantList{recorded}, QVariantList{tracked, recorded}}) {
      for (const qint64 focused : {launcher, shipping, qint64(0)}) {
        const QVariantMap session =
            ResidentGuide::processSession(candidates, clients, focused, lookup, alive, isLauncher);
        QCOMPARE(session.value("pid").toLongLong(), shipping);
        QCOMPARE(session.value("procStart").toLongLong(), qint64(51));
        // Quit closes the session's process tree: the game, never the launcher.
        const QSet<qint64> quitTree = ProcFs::processTree(table, session.value("pid").toLongLong());
        QVERIFY(quitTree.contains(shipping));
        QVERIFY(!quitTree.contains(launcher));
      }
    }
  }

  // R2: a tracked launcher whose game runs elsewhere is never picked by its own window.
  void guideNeverPicksALauncherByItsWindow() {
    constexpr qint64 heroic = 20;
    const QJsonArray clients{QJsonObject{{"pid", heroic}}};
    const QVariantList candidates{QVariantMap{{"pid", heroic}, {"procStart", 1}, {"source", "Heroic"}}};
    const auto none = [](qint64) { return std::optional<ResidentGuide::WindowProcess>{}; };
    const auto alive = [](qint64, qint64) { return true; };
    const auto isLauncher = [](qint64 pid) { return pid == heroic; };
    QVERIFY(ResidentGuide::processSession(candidates, clients, heroic, none, alive, isLauncher).isEmpty());
    QVERIFY(ResidentGuide::processSession(candidates, clients, 0, none, alive, isLauncher).isEmpty());
    // The same session is found when its process is a game.
    const auto notLauncher = [](qint64) { return false; };
    QCOMPARE(ResidentGuide::processSession(candidates, clients, heroic, none, alive, notLauncher)
                 .value("pid").toLongLong(), heroic);
    // The real check reads the process's name: this test process is no launcher.
    QVERIFY(!ResidentGuide::isLauncherPid(QCoreApplication::applicationPid()));
  }

  void registryFilesMustBeRegularFiles() {
    QTemporaryDir directory;
    const QString root = directory.path() + "/com.epicgames.eglv2";
    QVERIFY(QDir().mkpath(root));
    // A FIFO would block a read forever.
    QVERIFY(::mkfifo(QFile::encodeName(root + "/installations.jsonl").constData(), 0600) == 0);
    const LauncherScanResult result =
        EpicLauncherScanner::scan({.dataRoot = root, .launcherPath = {}, .imageCache = {}});
    QVERIFY(result.incomplete);
    QVERIFY(result.games.isEmpty());
  }

  void settingSurvivesSaveAndBackupRestore() {
    QTemporaryDir directory;
    AppSettings settings(directory.path() + "/settings.toml");
    QVERIFY(settings.epicEnabled());
    settings.setEpicEnabled(false);
    QFile file(directory.path() + "/settings.toml");
    QVERIFY(file.open(QIODevice::ReadOnly));
    // The recorder reads the same key from the file.
    QVERIFY(!EpicGames::sourceEnabled(QString::fromUtf8(file.readAll())));
    QVERIFY(EpicGames::sourceEnabled(QStringLiteral("steam_enabled = false\n")));
    AppSettings reloaded(directory.path() + "/settings.toml");
    QVERIFY(!reloaded.epicEnabled());

    QJsonObject saved = reloaded.backupSettings();
    QCOMPARE(saved.value("epic_enabled"), QJsonValue(false));
    QVERIFY(BackupArchive::settingNames().contains("epic_enabled"));
    AppSettings restored(directory.path() + "/restored.toml");
    QVERIFY(restored.applyBackupSettings(saved, true));
    QVERIFY(!restored.epicEnabled());
    // A backup from before Epic support leaves the current choice alone.
    saved.remove("epic_enabled");
    QVERIFY(restored.applyBackupSettings(saved, true));
    QVERIFY(!restored.epicEnabled());
  }
};

QTEST_GUILESS_MAIN(EpicLauncherTests)
#include "EpicLauncherTests.moc"
