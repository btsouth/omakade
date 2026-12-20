#include "CoreTests.h"
#include "CoreTestSupport.h"
#include "FakeHyprctl.h"
#include "sources/bottles/BottlesScanner.h"
#include "sources/geforcenow/GeForceNowScanner.h"
#include "sources/itch/ItchScanner.h"
#include "sources/minecraft/MinecraftScanner.h"
#include "sources/scummvm/ScummvmScanner.h"
#include "sources/xboxcloud/XboxCloudScanner.h"
#include "tracking/GameWindowTagger.h"
#include "tracking/LauncherInstalls.h"
#include "tracking/ProcFs.h"
#include "tracking/WindowSession.h"

#include <csignal>

using namespace CoreTestSupport;

namespace {

auto redirectCacheHome(const QString& path) {
  const bool wasSet = qEnvironmentVariableIsSet("XDG_CACHE_HOME");
  const QByteArray previous = qgetenv("XDG_CACHE_HOME");
  qputenv("XDG_CACHE_HOME", path.toUtf8());
  return qScopeGuard([wasSet, previous] {
    if (wasSet) {
      qputenv("XDG_CACHE_HOME", previous);
    } else {
      qunsetenv("XDG_CACHE_HOME");
    }
  });
}

// A manual game entry that runs `script` from `directory`.
QString manualLaunchTarget(const QString& id, const QString& script, const QString& directory,
                           const QStringList& arguments = {}) {
  return QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("id"), id},
                                                     {QStringLiteral("executable"), script},
                                                     {QStringLiteral("directory"), directory},
                                                     {QStringLiteral("arguments"),
                                                      QJsonArray::fromStringList(arguments)}})
                               .toJson(QJsonDocument::Compact));
}

void createHeroicFixture(const QString& root) {
  writeFile(
      root + QStringLiteral("/legendaryConfig/legendary/installed.json"),
      R"({"EpicApp":{"app_name":"EpicApp","title":"Epic Voyage","install_path":"/games/epic","is_dlc":false},"EpicDlc":{"app_name":"EpicDlc","title":"Epic DLC","install_path":"/games/dlc","is_dlc":true}})");
  writeFile(
      root + QStringLiteral("/store_cache/legendary_library.json"),
      R"({"library":[{"app_name":"EpicApp","title":"Epic Voyage","art_square":"https://example.test/epic-cover.jpg","art_background":"https://example.test/epic-hero.jpg"}]})");
  writeFile(root + QStringLiteral("/icons/EpicApp.jpg"), "cover");

  writeFile(root + QStringLiteral("/gog_store/installed.json"),
            R"({"installed":[{"appName":"12345","install_path":")" +
                (root + QStringLiteral("/gog-game")).toUtf8() + R"(","is_dlc":false}]})");
  writeFile(root + QStringLiteral("/gog-game/goggame-12345.info"),
            R"({"name":"GOG Quest","playTasks":[{"isPrimary":true,"type":"FileTask","path":"start.sh","arguments":"--profile \"couch mode\"","workingDir":""}]})");
  writeFile(root + QStringLiteral("/gog-game/start.sh"), "#!/bin/sh\n");
  writeFile(root + QStringLiteral("/store_cache/gog_library.json"),
            R"({"games":[{"app_name":"12345","title":"GOG Quest","art_square":""}]})");

  writeFile(root + QStringLiteral("/nile_config/nile/installed.json"),
            R"([{"id":"amazon-game","version":"1","path":"/games/amazon"}])");
  writeFile(
      root + QStringLiteral("/nile_config/nile/library.json"),
      R"([{"product":{"id":"amazon-game","title":"Amazon Trail","productDetail":{"iconUrl":"","details":{"backgroundUrl1":""}}}}])");

  writeFile(
      root + QStringLiteral("/sideload_apps/library.json"),
      R"({"games":[{"runner":"sideload","app_name":"j661Z9rpxqYRZSp45Jh92i","title":"Scott Pilgrim EX","install":{"executable":"/home/user/Games/Scott/Game.exe","platform":"Windows","is_dlc":false},"folder_name":"/home/user/Games/Scott","art_cover":"https://cdn2.steamgriddb.com/grid/cover.png","is_installed":true,"art_square":"https://cdn2.steamgriddb.com/grid/square.png"},{"runner":"sideload","app_name":"removedApp","title":"Removed","install":{"executable":"","platform":"Windows","is_dlc":false},"folder_name":"","is_installed":false}]})");
  writeFile(root + QStringLiteral("/images-cache/") +
                QString::fromLatin1(
                    QCryptographicHash::hash("https://cdn2.steamgriddb.com/grid/square.png",
                                             QCryptographicHash::Sha256)
                        .toHex()),
            "sideload cover");
  writeFile(
      root + QStringLiteral("/store/timestamp.json"),
      R"({"EpicApp":{"firstPlayed":"2026-08-01T20:00:00.000Z","lastPlayed":"2026-08-30T21:15:00.000Z","totalPlayed":125}})");
}

void createFaugusFixture(const QString& root) {
  writeFile(
      root + QStringLiteral("/games.json"),
      R"([{"gameid":"signal-hill","title":"Signal Hill","path":"~/Games/Signal/signal.exe","runner":"GE-Proton","playtime":7200},{"gameid":"linux-tool","title":"Linux Tool","path":"/games/linux-tool","runner":"Linux","playtime":0},{"gameid":"pokémon-外伝","title":"Pokémon 外伝","path":"/games/pokemon"},{"gameid":"signal-hill","title":"Duplicate","path":"/games/duplicate"},{"gameid":"bad;id","title":"Unsafe","path":"/games/unsafe"},{"gameid":"missing-path","title":"Missing Path","path":""}])");
  writeFile(root + QStringLiteral("/covers/signal-hill.png"), "cover");
  writeFile(root + QStringLiteral("/banners/signal-hill.png"), "hero");
  writeFile(root + QStringLiteral("/icons/linux-tool.png"), "icon");
}

void createBattleNetFixture(const QString& prefix) {
  writeFile(prefix + QStringLiteral("/drive_c/Program Files (x86)/Battle.net/Battle.net.exe"),
            "mz");
  writeFile(prefix + QStringLiteral("/drive_c/Program Files (x86)/World of Warcraft/cover.png"),
            "cover");
  writeFile(prefix + QStringLiteral("/drive_c/Program Files (x86)/Overwatch/library_hero.jpg"),
            "hero");
  writeFile(prefix + QStringLiteral("/drive_c/Program Files (x86)/Custom/game.exe"), "exe");
  writeFile(prefix + QStringLiteral("/drive_c/Program Files (x86)/Custom/icon.ico"), "icon");
  writeFile(prefix + QStringLiteral("/drive_c/users/steamuser/AppData/Roaming/Battle.net/"
                                    "Battle.net.config"),
            R"({"Games":{"wow":{"LastPlayed":1700000000},"Pro":{"LastPlayed":1700001000}}})");
  writeFile(prefix + QStringLiteral("/drive_c/ProgramData/Battle.net/Agent/product.db"),
            BattleNetScanner::encodeProductDb(
                {{QStringLiteral("agent"), QStringLiteral("agent"),
                  QStringLiteral("C:\\ProgramData\\Battle.net\\Agent"), true, true},
                 {QStringLiteral("wow"), QStringLiteral("wow"),
                  QStringLiteral("C:\\Program Files (x86)\\World of Warcraft"), true, true},
                 {QStringLiteral("pro"), QStringLiteral("pro"),
                  QStringLiteral("C:\\Program Files (x86)\\Overwatch"), true, true},
                 {QStringLiteral("d3"), QStringLiteral("d3"),
                  QStringLiteral("C:\\Program Files (x86)\\Diablo III"), false, false},
                 {QStringLiteral("custom_mod"), QStringLiteral("custom_mod"),
                  QStringLiteral("C:\\Program Files (x86)\\Custom"), true, true}}));
}

} // namespace

void CoreTests::launchActivityPersistsAndSortsExactly() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");

  {
    MockGameModel demo(nullptr, 20);
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
    LibraryFilterModel library;
    library.setSourceModel(&games);
    library.setMode(LibraryFilterModel::Mode::Recent);
    QCOMPARE(library.rowCount(), 9);

    library.setMode(LibraryFilterModel::Mode::All);
    int launchRow = -1;
    for (int row = 0; row < library.rowCount(); ++row) {
      if (library.get(row).value(QStringLiteral("appId")) == QStringLiteral("demo-10")) {
        launchRow = row;
        break;
      }
    }
    QVERIFY(launchRow >= 0);
    QVERIFY(library.recordLaunch(launchRow, QStringLiteral("Demo"), QString{},
                                 QStringLiteral("demo-10")));
    QVERIFY(!library.recordLaunch(launchRow, QStringLiteral("Steam"), QString{},
                                  QStringLiteral("10")));
    library.setSearchText(QStringLiteral("no-match-for-launch"));
    QCOMPARE(library.rowCount(), 0);
    QVERIFY(library.recordLaunchByIdentity(QStringLiteral("Demo"), QString{},
                                           QStringLiteral("demo-10")));
    QVERIFY(!library.recordLaunchByIdentity(QStringLiteral("Demo"), QString{},
                                            QStringLiteral("missing")));
    library.setSearchText({});
    library.setMode(LibraryFilterModel::Mode::Recent);
    QCOMPARE(library.rowCount(), 10);
    // The game just played leads Recent without the library's sort being changed.
    QCOMPARE(library.sortMode(), LibraryFilterModel::SortMode::Title);
    QCOMPARE(library.get(0).value(QStringLiteral("appId")).toString(),
             QStringLiteral("demo-10"));
    library.setSortMode(LibraryFilterModel::SortMode::RecentlyPlayed);
    QCOMPARE(library.get(0).value(QStringLiteral("appId")).toString(),
             QStringLiteral("demo-10"));
  }

  MockGameModel demo(nullptr, 20);
  UnifiedGameModel games(database);
  games.addSourceModel(&demo);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setMode(LibraryFilterModel::Mode::Recent);
  QCOMPARE(library.rowCount(), 10);
  library.setSortMode(LibraryFilterModel::SortMode::RecentlyPlayed);
  QCOMPARE(library.get(0).value(QStringLiteral("appId")).toString(),
           QStringLiteral("demo-10"));
}

void CoreTests::launchThatClosedRightAwayIsForgotten() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  const auto rowOf = [](const LibraryFilterModel& library, const QString& appId) {
    for (int row = 0; row < library.rowCount(); ++row) {
      if (library.get(row).value(QStringLiteral("appId")).toString() == appId) return row;
    }
    return -1;
  };
  const QString connection = QStringLiteral("forget-launch");
  const auto onDatabase = [&database, &connection](const auto& use) {
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
      db.setDatabaseName(database);
      QVERIFY(db.open());
      QSqlQuery query(db);
      use(query);
    }
    QSqlDatabase::removeDatabase(connection);
  };
  {
    MockGameModel demo(nullptr, 20);
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
  }
  // demo-12 was launched before, three times.
  onDatabase([](QSqlQuery& query) {
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO launch_activity(source, runner, app_id, last_launched, launch_count) "
        "VALUES('Demo', '', 'demo-12', 1000, 3)")));
  });

  {
    MockGameModel demo(nullptr, 20);
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
    LibraryFilterModel library;
    library.setSourceModel(&games);
    library.setMode(LibraryFilterModel::Mode::Recent);
    QCOMPARE(library.rowCount(), 10);
    QCOMPARE(rowOf(library, QStringLiteral("demo-10")), -1);

    // A game launched for the first time that closed right away is not recent.
    QVERIFY(library.recordLaunchByIdentity(QStringLiteral("Demo"), QString{},
                                           QStringLiteral("demo-10")));
    QCOMPARE(library.rowCount(), 11);
    QVERIFY(!games.forgetLaunch(QStringLiteral("Demo"), QStringLiteral("demo-11")));
    QVERIFY(games.forgetLaunch(QStringLiteral("Demo"), QStringLiteral("demo-10")));
    QCOMPARE(library.rowCount(), 10);
    QCOMPARE(rowOf(library, QStringLiteral("demo-10")), -1);
    // Only once, for the launch that was recorded.
    QVERIFY(!games.forgetLaunch(QStringLiteral("Demo"), QStringLiteral("demo-10")));

    // A game launched before goes back to when it was last launched.
    const int launchRow = rowOf(library, QStringLiteral("demo-12"));
    QVERIFY(launchRow >= 0);
    QCOMPARE(library.get(launchRow).value(QStringLiteral("lastPlayed")).toLongLong(), 1000);
    QVERIFY(library.recordLaunch(launchRow, QStringLiteral("Demo"), QString{},
                                 QStringLiteral("demo-12")));
    library.setMode(LibraryFilterModel::Mode::All);
    const int playedRow = rowOf(library, QStringLiteral("demo-12"));
    QVERIFY(library.get(playedRow).value(QStringLiteral("lastPlayed")).toLongLong() > 1000);
    QVERIFY(games.forgetLaunch(QStringLiteral("Demo"), QStringLiteral("demo-12")));
    QCOMPARE(library.get(playedRow).value(QStringLiteral("lastPlayed")).toLongLong(), 1000);
  }

  onDatabase([](QSqlQuery& query) {
    QVERIFY(query.exec(QStringLiteral("SELECT app_id, last_launched, launch_count FROM launch_activity")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("demo-12"));
    QCOMPARE(query.value(1).toLongLong(), 1000);
    QCOMPARE(query.value(2).toInt(), 3);
    QVERIFY(!query.next());
  });
}

void CoreTests::organizationPersistsAndFilters() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");

  {
    MockGameModel demo(nullptr, 20);
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
    LibraryFilterModel library;
    library.setSourceModel(&games);
    int gameRow = -1;
    for (int row = 0; row < library.rowCount(); ++row) {
      if (library.get(row).value(QStringLiteral("appId")) == QStringLiteral("demo-10")) {
        gameRow = row;
        break;
      }
    }
    QVERIFY(gameRow >= 0);
    QVERIFY(!library.setCompletionStatus(gameRow, QStringLiteral("finished-ish")));
    QVERIFY(library.setCompletionStatus(gameRow, QStringLiteral("Playing")));
    QVERIFY(library.setTags(gameRow, QStringLiteral("Co-op, RPG, co-OP, Long game")));
    QVERIFY(library.createCollection(QStringLiteral("Weekend")));
    QVERIFY(!library.createCollection(QStringLiteral("weekend")));
    QVERIFY(library.setCollectionMembership(gameRow, QStringLiteral("Weekend"), true));

    const QVariantMap game = library.get(gameRow);
    QCOMPARE(game.value(QStringLiteral("completionStatus")).toString(),
             QStringLiteral("playing"));
    QCOMPARE(game.value(QStringLiteral("tags")).toStringList(),
             QStringList({QStringLiteral("Co-op"), QStringLiteral("Long game"),
                          QStringLiteral("RPG")}));
    QCOMPARE(game.value(QStringLiteral("collections")).toStringList(),
             QStringList({QStringLiteral("Weekend")}));
    QCOMPARE(library.collectionNames(), QStringList({QStringLiteral("Weekend")}));
    QCOMPARE(library.tagNames(),
             QStringList({QStringLiteral("Co-op"), QStringLiteral("Long game"),
                          QStringLiteral("RPG")}));

    library.setCompletionFilter(QStringLiteral("playing"));
    QCOMPARE(library.rowCount(), 1);
    library.setCompletionFilter({});
    library.setCollectionFilter(QStringLiteral("Weekend"));
    QCOMPARE(library.rowCount(), 1);
    library.setCollectionFilter({});
    library.setTagFilter(QStringLiteral("rpg"));
    QCOMPARE(library.rowCount(), 1);
    library.setSearchText(QStringLiteral("Long game"));
    QCOMPARE(library.rowCount(), 1);
  }

  MockGameModel demo(nullptr, 20);
  UnifiedGameModel games(database);
  games.addSourceModel(&demo);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setCompletionFilter(QStringLiteral("playing"));
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(library.get(0).value(QStringLiteral("appId")).toString(),
           QStringLiteral("demo-10"));
  QCOMPARE(library.get(0).value(QStringLiteral("collections")).toStringList(),
           QStringList({QStringLiteral("Weekend")}));
  QVERIFY(library.deleteCollection(QStringLiteral("weekend")));
  QVERIFY(library.collectionNames().isEmpty());
  QVERIFY(library.get(0).value(QStringLiteral("collections")).toStringList().isEmpty());
}

void CoreTests::launcherTracksRunningGames() {
  GameLauncher launcher;
  QSignalSpy running(&launcher, &GameLauncher::gameRunningChanged);
  QVERIFY(!launcher.gameRunning());
  QVERIFY(!launcher.startTracked(
      LaunchCommand{QStringLiteral("/nonexistent/omakade-missing-binary"), {}}));
  QVERIFY(!launcher.gameRunning());
  QCOMPARE(running.count(), 0);

  QVERIFY(launcher.startTracked(
      LaunchCommand{QStringLiteral("sleep"), {QStringLiteral("0.5")}}));
  QVERIFY(launcher.gameRunning());
  QCOMPARE(running.count(), 1);
  QVERIFY(launcher.startTracked(
      LaunchCommand{QStringLiteral("sleep"), {QStringLiteral("0.2")}}));
  QCOMPARE(running.count(), 1);  // A second game does not toggle the flag.
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 10000);
  QCOMPARE(running.count(), 2);
}

void CoreTests::taggerFollowsEveryTrackedGame() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto state = redirectVariable("XDG_STATE_HOME", directory.filePath("state").toUtf8());
  const auto data = redirectVariable("XDG_DATA_HOME", directory.filePath("data").toUtf8());
  FakeHyprland::FakeHyprctl hyprctl;
  GameLauncher launcher;
  GameWindowTagger tagger([&launcher] { return launcher.trackedGames(); });
  QObject::connect(&launcher, &GameLauncher::trackedGamesChanged, &tagger,
                   &GameWindowTagger::gamesChanged);
  // A Heroic game is tracked but never tagged, so it alone leaves the tagger idle.
  launcher.m_launchIdentity = {{"source", "Heroic"}, {"appId", "first"}, {"path", "first"}};
  QVERIFY(launcher.startTracked(LaunchCommand{QStringLiteral("sleep"), {QStringLiteral("30")}}));
  launcher.m_launchIdentity = {{"source", "Dolphin"}, {"appId", "second"}, {"path", "second"}};
  QVERIFY(launcher.startTracked(LaunchCommand{QStringLiteral("sleep"), {QStringLiteral("30")}}));
  const auto games = launcher.trackedGames();
  const auto stop = qScopeGuard([&games] {
    for (const auto& game : games)
      (void)ProcFs::sendSignal(game.toMap().value("pid").toLongLong(), SIGKILL);
  });
  QCOMPARE(games.size(), 2);
  const qint64 pid = games.last().toMap().value("pid").toLongLong();
  hyprctl.set("clients", "[" + FakeHyprland::client("0xd5", pid) + "]");
  tagger.scan();
  QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.window.tag"), 1);
}

void CoreTests::launcherReportsGamesThatCloseRightAway() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto state = redirectVariable("XDG_STATE_HOME", directory.filePath("state").toUtf8());
  const auto data = redirectVariable("XDG_DATA_HOME", directory.filePath("data").toUtf8());
  // A stand-in MangoHud, so the launch writes the per-launch settings it would use.
  const QString mangohud = directory.filePath("bin/mangohud");
  writeFile(mangohud, "#!/bin/sh\nexec \"$@\"\n");
  QVERIFY(QFile::setPermissions(mangohud, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const auto path = redirectPath(directory.filePath("bin") + QLatin1Char(':') + qEnvironmentVariable("PATH"));

  QVERIFY(GameLauncher::watchesEarlyExit(QStringLiteral("Manual")));
  QVERIFY(GameLauncher::watchesEarlyExit(QStringLiteral("Ports")));
  QVERIFY(GameLauncher::watchesEarlyExit(QStringLiteral("RetroArch")));
  QVERIFY(GameLauncher::watchesEarlyExit(QStringLiteral("GOG")));
  for (const QString& handoff : {QStringLiteral("Steam"), QStringLiteral("Heroic"), QStringLiteral("Lutris"),
                                 QStringLiteral("Faugus"), QStringLiteral("Xodus Nexus"),
                                 QStringLiteral("Battle.net"), QString{}})
    QVERIFY2(!GameLauncher::watchesEarlyExit(handoff), qPrintable(handoff));

  // A program that is the game itself and closes within the window is reported, with what
  // it printed. timeout prints to stderr as it ends sleep, and exits 124.
  const QString timeout = QStandardPaths::findExecutable(QStringLiteral("timeout"));
  QVERIFY(!timeout.isEmpty());
  const QString id = QStringLiteral("closes-fast");
  const QString target = manualLaunchTarget(id, timeout, directory.path(),
                                            {QStringLiteral("-v"), QStringLiteral("0.4"),
                                             QStringLiteral("sleep"), QStringLiteral("5")});
  const QString log = GameLauncher::launchLogPath(QStringLiteral("Manual"), id);
  QVERIFY(log.startsWith(directory.filePath("state")));

  GameLauncher launcher;
  launcher.m_trackTimer.setInterval(50);
  QSignalSpy closed(&launcher, &GameLauncher::gameClosedEarly);
  QVERIFY(launcher.launch(QStringLiteral("Manual"), id, false, {}, {}, target));
  QCOMPARE(launcher.trackedGames().size(), 1);
  const QString socket = launcher.trackedGames().first().toMap().value("mangoSocket").toString();
  QVERIFY(!socket.isEmpty());
  QString config;
  QDirIterator configs(directory.filePath("data"), {socket + QStringLiteral(".conf")}, QDir::Files,
                       QDirIterator::Subdirectories);
  if (configs.hasNext()) config = configs.next();
  QVERIFY2(!config.isEmpty(), "The launch wrote no MangoHud settings");

  QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 5000);
  const QVariantMap game = closed.first().first().toMap();
  QCOMPARE(game.value("source").toString(), QStringLiteral("Manual"));
  QCOMPARE(game.value("appId").toString(), id);
  QCOMPARE(game.value("logPath").toString(), log);
  QVERIFY(!launcher.gameRunning());
  QVERIFY2(!QFileInfo::exists(config), "MangoHud settings outlived the game");
  const auto readLog = [](const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
  };
  QByteArray output = readLog(log);
  QVERIFY(output.contains("Omakade started: " + timeout.toUtf8()));
  QVERIFY(output.contains("timeout: "));
  QCOMPARE(QFileInfo(log).permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup |
                                           QFile::WriteOther),
           QFile::Permissions{});

  // A game that runs past the window is not reported, and its next run appends to the log.
  launcher.setEarlyExitWindow(200);
  QVERIFY(launcher.launch(QStringLiteral("Manual"), id, false, {}, {}, target));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QCOMPARE(closed.count(), 1);
  output = readLog(log);
  QCOMPARE(output.count("Omakade started: "), 2);
  QCOMPARE(output.count("timeout: "), 2);

  // Something that is not a game Omakade runs itself, such as a launcher handing off, is not.
  launcher.setEarlyExitWindow(5000);
  QVERIFY(launcher.startTracked(LaunchCommand{QStringLiteral("sleep"), {QStringLiteral("0.2")}}));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 1);

  // A game that exits at once is reported, whether Omakade saw it running or not.
  const QString falseProgram = QStandardPaths::findExecutable(QStringLiteral("false"));
  QVERIFY(!falseProgram.isEmpty());
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("exits"), false, {}, {},
                          manualLaunchTarget(QStringLiteral("exits"), falseProgram, directory.path())));
  QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 2, 5000);
  QCOMPARE(closed.last().first().toMap().value("appId").toString(), QStringLiteral("exits"));

  // A script can hand its game to a launcher that is already open, such as with
  // `steam steam://rungameid/...`, and exit at once. That is not reported, and what it
  // printed is still kept.
  const QString handoff = directory.filePath("hands-off.sh");
  writeFile(handoff, "#!/bin/sh\necho 'handing the game over'\necho 'to a launcher' >&2\nexit 0\n");
  QVERIFY(QFile::setPermissions(handoff, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("hands-off"), false, {}, {},
                          manualLaunchTarget(QStringLiteral("hands-off"), handoff, directory.path())));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 2);
  output = readLog(GameLauncher::launchLogPath(QStringLiteral("Manual"), QStringLiteral("hands-off")));
  QVERIFY(output.contains("handing the game over\n"));
  QVERIFY(output.contains("to a launcher\n"));

  // Neither is a program given a link to open.
  const QString trueProgram = QStandardPaths::findExecutable(QStringLiteral("true"));
  QVERIFY(!trueProgram.isEmpty());
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("link"), false, {}, {},
                          manualLaunchTarget(QStringLiteral("link"), trueProgram, directory.path(),
                                             {QStringLiteral("steam://rungameid/620")})));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 2);

  // Nor is a wrapper such as env or flatpak, which may start a launcher that hands off.
  const QString envProgram = QStandardPaths::findExecutable(QStringLiteral("env"));
  QVERIFY(!envProgram.isEmpty());
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("env-wrapper"), false, {}, {},
                          manualLaunchTarget(QStringLiteral("env-wrapper"), envProgram,
                                             directory.path(),
                                             {QStringLiteral("OMAKADE_TEST=1"), falseProgram})));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 2);

  // A wrapper that starts the game and exits is not reported while the game runs, and the
  // game keeps its MangoHud settings.
  const QString shell = QStandardPaths::findExecutable(QStringLiteral("sh"));
  QVERIFY(!shell.isEmpty());
  const auto mangoConfigs = [&directory] {
    QStringList found;
    QDirIterator configs(directory.filePath("data"), {QStringLiteral("omakade-*.conf")},
                         QDir::Files, QDirIterator::Subdirectories);
    while (configs.hasNext()) found.append(configs.next());
    return found;
  };
  QCOMPARE(mangoConfigs().size(), 0);
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("wrapper"), false, {}, {},
                          manualLaunchTarget(QStringLiteral("wrapper"), shell, directory.path(),
                                             {QStringLiteral("-c"), QString::fromLatin1(
                                                  QByteArray("(") + kWaitForGameRelease + ") & exit 0")})));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 2);
  QCOMPARE(mangoConfigs().size(), 1);
  writeFile(directory.filePath("release-game"), {});

  // A game already gone when Omakade goes to follow it is reported once, without ever
  // counting as running. No process can have the kernel's pid limit as its id.
  constexpr qint64 neverAPid = 4 * 1024 * 1024;
  QSignalSpy running(&launcher, &GameLauncher::gameRunningChanged);
  launcher.m_launchIdentity = {{QStringLiteral("source"), QStringLiteral("Manual")},
                               {QStringLiteral("appId"), QStringLiteral("vanished")}};
  launcher.trackProcess(neverAPid, true, log);
  launcher.trackProcess(neverAPid, false, {});
  launcher.m_launchIdentity.clear();
  QVERIFY(launcher.trackedGames().isEmpty());
  QCOMPARE(closed.count(), 2);
  QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 3, 1000);
  QCOMPARE(closed.last().first().toMap().value("appId").toString(), QStringLiteral("vanished"));
  QCOMPARE(closed.last().first().toMap().value("logPath").toString(), log);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 3);
  QCOMPARE(running.count(), 0);

  // A game the user stops is not reported as having closed by itself.
  const QString waitsTarget =
      manualLaunchTarget(QStringLiteral("waits"), QStandardPaths::findExecutable(QStringLiteral("sleep")),
                         directory.path(), {QStringLiteral("3")});
  const auto stopLaunched = [&launcher] {
    QVERIFY(launcher.lastLaunchedPid() > 0);
    QCOMPARE(::kill(static_cast<pid_t>(launcher.lastLaunchedPid()), SIGTERM), 0);
    QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  };
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("waits"), false, {}, {}, waitsTarget));
  QVERIFY(launcher.gameRunning());
  launcher.forgetEarlyExit(QStringLiteral("manual"), QStringLiteral("waits"));
  stopLaunched();
  QTest::qWait(100);
  QCOMPARE(closed.count(), 3);
  // Stopping another game leaves this one's report alone.
  QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("waits"), false, {}, {}, waitsTarget));
  launcher.forgetEarlyExit(QStringLiteral("Manual"), QStringLiteral("other"));
  stopLaunched();
  QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 4, 1000);
  QCOMPARE(closed.last().first().toMap().value("appId").toString(), QStringLiteral("waits"));
}

void CoreTests::launchLogKeepsNewestOutputUnderCap() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath("game.log");
  QByteArray contents;
  for (int line = 0; line < 1000; ++line) contents += "line " + QByteArray::number(line) + '\n';
  writeFile(path, contents);
  QVERIFY(!GameLauncher::trimLaunchLog(path, contents.size()));
  QCOMPARE(QFileInfo(path).size(), contents.size());
  QVERIFY(!GameLauncher::trimLaunchLog(directory.filePath("missing.log"), 10));

  QVERIFY(GameLauncher::trimLaunchLog(path, 4096));
  const auto readAll = [](const QString& file) {
    QFile input(file);
    return input.open(QIODevice::ReadOnly) ? input.readAll() : QByteArray{};
  };
  const QByteArray trimmed = readAll(path);
  QVERIFY(trimmed.size() <= 4096);
  QVERIFY(trimmed.startsWith("--- Omakade removed older output"));
  // The newest output is kept, from the start of a line.
  const QByteArray kept = trimmed.mid(trimmed.indexOf('\n') + 1);
  QVERIFY(kept.size() > 1000);
  QVERIFY(kept.startsWith("line "));
  QVERIFY(contents.endsWith(kept));

  // Omakade cuts a running game's log as it polls, and a large log at the next launch.
  const auto state = redirectVariable("XDG_STATE_HOME", directory.filePath("state").toUtf8());
  const QString script = directory.filePath("noisy.sh");
  writeFile(script, "#!/bin/sh\nyes 'a noisy line of game output' | head -c 3000000\n" + QByteArray(kWaitForGameRelease));
  QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const QString id = QStringLiteral("noisy");
  const QString log = GameLauncher::launchLogPath(QStringLiteral("Manual"), id);
  GameLauncher launcher;
  launcher.m_trackTimer.setInterval(50);
  QVERIFY(launcher.launch(QStringLiteral("Manual"), id, false, {}, {},
                          manualLaunchTarget(id, script, directory.path())));
  QTRY_VERIFY_WITH_TIMEOUT(readAll(log).startsWith("--- Omakade removed older output"), 5000);
  QVERIFY(QFileInfo(log).size() <= GameLauncher::kLaunchLogCap);
  QVERIFY(readAll(log).contains("a noisy line of game output\n"));
  QVERIFY(launcher.gameRunning());
  writeFile(directory.filePath("release-game"), {});
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);

  QByteArray large(3 * 1024 * 1024, 'x');
  for (qsizetype at = 99; at < large.size(); at += 100) large[at] = '\n';
  writeFile(log, large);
  const QString quiet = directory.filePath("quiet.sh");
  writeFile(quiet, "#!/bin/sh\necho done\n");
  QVERIFY(QFile::setPermissions(quiet, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  QVERIFY(launcher.launch(QStringLiteral("Manual"), id, false, {}, {},
                          manualLaunchTarget(id, quiet, directory.path())));
  QVERIFY(QFileInfo(log).size() <= GameLauncher::kLaunchLogCap);
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);

  // At startup Omakade cuts every log, such as one something a game left running kept
  // writing to after Omakade stopped following it.
  const QString orphan = GameLauncher::launchLogPath(QStringLiteral("Manual"), QStringLiteral("orphan"));
  writeFile(orphan, large);
  const QString other = GameLauncher::launchLogDirectory() + QStringLiteral("/notes.txt");
  writeFile(other, large);
  QCOMPARE(GameLauncher::trimLaunchLogs(), 1);
  QVERIFY(QFileInfo(orphan).size() <= GameLauncher::kLaunchLogCap);
  QVERIFY(readAll(orphan).startsWith("--- Omakade removed older output"));
  QCOMPARE(QFileInfo(other).size(), large.size());
}

void CoreTests::staleMangoConfigsAreSweptOnlyWhenUnused() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto data = redirectVariable("XDG_DATA_HOME", directory.filePath("data").toUtf8());
  const QString folder =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/guide-mangohud");
  QVERIFY(folder.startsWith(directory.filePath("data")));
  QCOMPARE(GameLauncher::sweepStaleMangoConfigs(), 0);
  const QDateTime old = QDateTime::currentDateTime().addSecs(-3600);
  const auto write = [&folder](const QString& name, const QDateTime& modified) {
    const QString config = folder + QLatin1Char('/') + name;
    writeFile(config, "no_display\n");
    QFile file(config);
    if (modified.isValid() && (!file.open(QIODevice::ReadWrite) ||
                               !file.setFileTime(modified, QFileDevice::FileModificationTime)))
      return QString{};
    return config;
  };
  const QString stale = write(QStringLiteral("omakade-stale.conf"), old);
  const QString live = write(QStringLiteral("omakade-live.conf"), old);
  const QString fresh = write(QStringLiteral("omakade-fresh.conf"), {});
  const QString other = write(QStringLiteral("someone-else.conf"), old);
  QVERIFY(!stale.isEmpty() && !live.isEmpty() && !fresh.isEmpty() && !other.isEmpty());

  // A game still running from an earlier session keeps its settings.
  QProcess game;
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("MANGOHUD_CONFIGFILE"), live);
  game.setProcessEnvironment(environment);
  game.start(QStringLiteral("sleep"), {QStringLiteral("30")});
  QVERIFY(game.waitForStarted());
  const auto stop = qScopeGuard([&game] {
    game.kill();
    game.waitForFinished();
  });
  QCOMPARE(GameLauncher::sweepStaleMangoConfigs(), 1);
  QVERIFY(!QFileInfo::exists(stale));
  QVERIFY(QFileInfo::exists(live));
  QVERIFY(QFileInfo::exists(fresh));
  QVERIFY(QFileInfo::exists(other));
}

void CoreTests::lutrisLauncherBuildsSafeCommands() {
  const LaunchCommand native = GameLauncher::lutrisCommand(QStringLiteral("42"), false);
  QCOMPARE(native.program, QStringLiteral("lutris"));
  QCOMPARE(native.arguments, QStringList{QStringLiteral("lutris:rungameid/42")});
  const LaunchCommand flatpak = GameLauncher::lutrisCommand(QStringLiteral("42"), true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments,
           QStringList({QStringLiteral("run"), QStringLiteral("net.lutris.Lutris"),
                        QStringLiteral("lutris:rungameid/42")}));
  QVERIFY(!GameLauncher::lutrisCommand(QStringLiteral("42;touch /tmp/nope"), false).isValid());
}

void CoreTests::heroicOwnedLibrariesImportWithoutInstalledInventories() {
  QTemporaryDir directory;
  const QString root = directory.filePath("heroic");
  writeFile(root + "/store_cache/legendary_library.json",
            R"({"library":[{"app_name":"epic","title":"Epic Owned","is_installed":true},{"app_name":"dlc","title":"DLC","install":{"is_dlc":true}}]})");
  writeFile(root + "/store_cache/gog_library.json",
            R"({"games":[{"app_name":"123","title":"GOG Owned"}]})");
  writeFile(root + "/store_cache/nile_library.json",
            R"({"library":[{"app_name":"amazon","title":"Amazon Owned"}]})");
  const auto result = HeroicScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 3);
  QCOMPARE(result.roots, QStringList{root});
  for (const auto& game : result.games) {
    QVERIFY(!game.installed);
    QVERIFY(game.installPath.isEmpty());
  }
  HeroicGameModel model(directory.filePath("library.sqlite3"));
  model.refreshFromRoots({root});
  UnifiedGameModel unified; unified.addSourceModel(&model);
  LibraryFilterModel filter; filter.setSourceModel(&unified);
  QCOMPARE(filter.rowCount(), 0);
  filter.setAvailability(LibraryFilterModel::Availability::AllGames);
  QCOMPARE(filter.rowCount(), 3);
  filter.setAvailability(LibraryFilterModel::Availability::ReadyToInstall);
  QCOMPARE(filter.rowCount(), 3);
  for (int row = 0; row < unified.rowCount(); ++row) {
    const auto choice = unified.preferredInstallation(row);
    QVERIFY(choice.contains("installed"));
    QVERIFY(!choice.value("installed").toBool());
    QVERIFY(!choice.value("launchAvailable").toBool());
    ReviewAvailability::Entry entry;
    entry.key = "owned"; entry.source = "Heroic";
    entry.installedKnown = true; entry.installed = false;
    const auto availability = ReviewAvailability::evaluate({entry}, {}, {}, {});
    QVERIFY(!availability.first().launchable);
    QVERIFY(!availability.first().reasons.contains("missing-file"));
  }
}

void CoreTests::heroicOwnedAvailabilityPersistsAndTracksUninstall() {
  QTemporaryDir directory;
  const QString root = directory.filePath("heroic");
  const QString db = directory.filePath("library.sqlite3");
  createHeroicFixture(root);
  HeroicGameModel model(db);
  model.refreshFromRoots({root});
  auto epicRow = [&] {
    for (int row = 0; row < model.rowCount(); ++row)
      if (model.index(row).data(GameRoles::AppId).toString() == "EpicApp") return row;
    return -1;
  };
  QVERIFY(epicRow() >= 0);
  model.toggleFavorite(epicRow());
  model.toggleHidden(epicRow());
  QVERIFY(model.index(epicRow()).data(GameRoles::Installed).toBool());
  writeFile(root + "/legendaryConfig/legendary/installed.json", "[]");
  model.refreshFromRoots({root});
  QVERIFY(model.index(epicRow()).data(GameRoles::Installed).toBool());
  writeFile(root + "/legendaryConfig/legendary/installed.json", "{}");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 4);
  QVERIFY(!model.index(epicRow()).data(GameRoles::Installed).toBool());
  QVERIFY(model.index(epicRow()).data(GameRoles::Favorite).toBool());
  QVERIFY(model.index(epicRow()).data(GameRoles::Hidden).toBool());
  QVERIFY(model.index(epicRow()).data(GameRoles::InstallPath).toString().isEmpty());
  {
    HeroicGameModel reloaded(db);
    QCOMPARE(reloaded.rowCount(), 4);
    QVERIFY(!reloaded.index(epicRow()).data(GameRoles::Installed).toBool());
  }
  createHeroicFixture(root);
  model.refreshFromRoots({root});
  QVERIFY(model.index(epicRow()).data(GameRoles::Installed).toBool());
  QVERIFY(model.index(epicRow()).data(GameRoles::Favorite).toBool());
  // An unavailable duplicate origin retains known ownership until both refresh.
  const QString other = directory.filePath("flatpak-heroic");
  writeFile(other + "/store_cache/legendary_library.json",
            R"({"library":[{"app_name":"EpicApp","title":"Epic Voyage"}]})");
  writeFile(root + "/legendaryConfig/legendary/installed.json", "{}");
  model.refreshFromRoots({root, other});
  QVERIFY(!model.index(epicRow()).data(GameRoles::Installed).toBool());
  QVERIFY(QFile::remove(other + "/store_cache/legendary_library.json"));
  model.refreshFromRoots({root, other}); // A partial scan must keep the absent origin too.
  writeFile(root + "/store_cache/legendary_library.json", R"({"library":[]})");
  model.refreshFromRoots({root, other});
  QVERIFY(epicRow() >= 0);
  writeFile(other + "/store_cache/legendary_library.json", R"({"library":[]})");
  model.refreshFromRoots({root, other});
  QCOMPARE(epicRow(), -1);
  // A valid empty owned library is authoritative after an uninstall.
  writeFile(root + "/legendaryConfig/legendary/installed.json", "{}");
  writeFile(root + "/store_cache/legendary_library.json", R"({"library":[]})");
  const QString unrelated = directory.filePath("Games");
  QVERIFY(QDir().mkpath(unrelated));
  model.refreshFromRoots({root, unrelated});
  QCOMPARE(epicRow(), -1);
  QVERIFY(QFile::remove(root + "/store_cache/legendary_library.json"));
  model.refreshFromRoots({root});
  QCOMPARE(epicRow(), -1); // A missing cache must not resurrect previously removed ownership.
}

void CoreTests::heroicOwnedCacheFailuresKeepPreviousLibrary() {
  QTemporaryDir directory;
  const QString root = directory.filePath("heroic");
  const QString cache = root + "/store_cache/legendary_library.json";
  writeFile(cache, R"({"library":[{"app_name":"owned","title":"Owned"}]})");
  HeroicGameModel model(directory.filePath("library.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  for (const QByteArray bad : {QByteArray("not json"), QByteArray("[]"),
                             QByteArray(R"({"library":null})"),
                             QByteArray(R"({"library":{}})"),
                             QByteArray(R"({"unexpected":true})"),
                             QByteArray(R"({"library":[{"title":"Missing ID"}]})"),
                             QByteArray(R"({"library":[{"app_name":"../escape","title":"Unsafe ID"}]})")}) {
    writeFile(cache, bad);
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 1);
    QVERIFY(model.statusText().contains("kept cached results"));
  }
  QVERIFY(QFile::remove(cache));
  // Another inventory keeps this a detected Heroic root.
  writeFile(root + "/legendaryConfig/legendary/installed.json", "{}");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(!model.index(0).data(GameRoles::Installed).toBool());
  const QString other = directory.filePath("flatpak-heroic");
  writeFile(other + "/store_cache/legendary_library.json", R"({"library":[]})");
  model.refreshFromRoots({other});
  QCOMPARE(model.rowCount(), 1); // Missing original config root is not proof ownership vanished.
}

void CoreTests::heroicEmptyStoreCachesDoNotBlockInstalledGogGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.filePath("heroic");
  const QString gamePath = directory.filePath("shared/GOG Galaxy/Games/Cyberpunk 2077");
  const QString db = directory.filePath("library.sqlite3");
  writeFile(root + "/store_cache/legendary_library.json", "{}");
  writeFile(root + "/store_cache/nile_library.json", "{}");
  writeFile(root + "/gog_store/installed.json",
            R"({"installed":[{"appName":"1423049311","install_path":")" +
                gamePath.toUtf8() + R"(","is_dlc":false,"platform":"windows"}]})");
  writeFile(gamePath + "/goggame-1423049311.info",
            R"({"name":"Cyberpunk 2077","playTasks":[{"isPrimary":true,"type":"FileTask","path":"bin/x64/Cyberpunk2077.exe"}]})");
  writeFile(gamePath + "/bin/x64/Cyberpunk2077.exe", "game");

  const auto result = HeroicScanner::scan({root});
  QVERIFY(!result.incomplete);
  QVERIFY(result.warnings.isEmpty());
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.first().runner, QStringLiteral("gog"));

  HeroicGameModel model(db);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.index(0).data(GameRoles::AppId).toString(), QStringLiteral("1423049311"));
  QCOMPARE(model.index(0).data(GameRoles::Source).toString(), QStringLiteral("Heroic"));
  QCOMPARE(model.index(0).data(GameRoles::InstallPath).toString(), gamePath);
  QVERIFY(model.index(0).data(GameRoles::Installed).toBool());
  HeroicGameModel reloaded(db);
  QCOMPARE(reloaded.rowCount(), 1);
  QCOMPARE(reloaded.index(0).data(GameRoles::InstallPath).toString(), gamePath);
  QVERIFY(reloaded.index(0).data(GameRoles::Installed).toBool());
}

void CoreTests::heroicEmptyStoreCachesPreserveOwnedGames() {
  // An uninitialized cache is not proof ownership vanished, unlike an explicit empty array.
  for (const QString& filename : {QStringLiteral("legendary_library.json"),
                                  QStringLiteral("nile_library.json"),
                                  QStringLiteral("gog_library.json")}) {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString root = directory.filePath("heroic");
    const QString cache = root + "/store_cache/" + filename;
    const QByteArray field = filename == "gog_library.json" ? "games" : "library";
    writeFile(cache, "{\"" + field + R"(":[{"app_name":"123","title":"Owned"}]})");
    HeroicGameModel model(directory.filePath("library.sqlite3"));
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 1);
    model.toggleFavorite(0);

    writeFile(cache, "{}");
    const auto result = HeroicScanner::scan({root});
    QVERIFY(!result.incomplete);
    QVERIFY(result.warnings.isEmpty());
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 1);
    QVERIFY(!model.index(0).data(GameRoles::Installed).toBool());
    QVERIFY(model.index(0).data(GameRoles::Favorite).toBool());

    writeFile(cache, "{\"" + field + "\":[]}");
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 0);
  }
}

void CoreTests::heroicOwnedDuplicateRootsPreferInstalled() {
  QTemporaryDir directory;
  const QString native = directory.filePath("heroic");
  const QString flatpak = directory.filePath(".var/app/com.heroicgameslauncher.hgl/config/heroic");
  writeFile(native + "/store_cache/legendary_library.json",
            R"({"library":[{"app_name":"same","title":"Same"},{"app_name":"same","title":"Duplicate"}]})");
  writeFile(flatpak + "/legendaryConfig/legendary/installed.json",
            R"({"same":{"app_name":"same","title":"Same","install_path":"/games/same"}})");
  writeFile(flatpak + "/store/timestamp.json", R"({"same":{"totalPlayed":125,"lastPlayed":"2026-08-30T21:15:00.000Z"}})");
  const auto result = HeroicScanner::scan({native, flatpak});
  QCOMPARE(result.games.size(), 1);
  QVERIFY(result.games.first().installed);
  QVERIFY(result.games.first().flatpak);
  QCOMPARE(result.games.first().installPath, QStringLiteral("/games/same"));
  QCOMPARE(result.games.first().playtimeMinutes, 125);
  QVERIFY(result.games.first().lastPlayed > 0);
  const QString db = directory.filePath("library.sqlite3");
  HeroicGameModel model(db); model.refreshFromRoots({native, flatpak});
  HeroicGameModel reloaded(db);
  QCOMPARE(reloaded.index(0).data(GameRoles::PlaytimeSeconds).toLongLong(), qint64(125 * 60));
}

void CoreTests::heroicInstalledColumnMigratesExistingDatabase() {
  QTemporaryDir directory;
  const QString dbPath = directory.filePath("library.sqlite3");
  const QString connection = "heroic-installed-migration";
  {
    auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
    db.setDatabaseName(dbPath); QVERIFY(db.open());
    QSqlQuery query(db);
    QVERIFY(query.exec("CREATE TABLE heroic_games(game_key TEXT PRIMARY KEY, app_id TEXT, runner TEXT, name TEXT, directory TEXT, cover_path TEXT, hero_path TEXT, flatpak INTEGER DEFAULT 0, favorite INTEGER DEFAULT 0, hidden INTEGER DEFAULT 0, observed_at INTEGER, playtime_minutes INTEGER DEFAULT 0, last_played INTEGER DEFAULT 0)"));
    QVERIFY(query.exec("INSERT INTO heroic_games(game_key, app_id, runner, name, observed_at) VALUES('legendary:old','old','legendary','Old Installed',1)"));
  }
  QSqlDatabase::removeDatabase(connection);
  HeroicGameModel model(dbPath);
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.index(0).data(GameRoles::Installed).toBool());
}

void CoreTests::heroicScannerImportsEpicGogAndAmazon() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/heroic");
  createHeroicFixture(root);

  const HeroicScanResult result = HeroicScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 4);
  QCOMPARE(result.games.at(0).runner, QStringLiteral("legendary"));
  QCOMPARE(result.games.at(0).title, QStringLiteral("Epic Voyage"));
  QVERIFY(result.games.at(0).coverPath.endsWith(QStringLiteral("EpicApp.jpg")));
  QCOMPARE(result.games.at(0).playtimeMinutes, 125);
  QVERIFY(result.games.at(0).lastPlayed > 0);
  QCOMPARE(result.games.at(1).runner, QStringLiteral("gog"));
  QCOMPARE(result.games.at(1).title, QStringLiteral("GOG Quest"));
  QCOMPARE(result.games.at(1).playtimeMinutes, 0);
  const std::optional<GogLaunchTask> launchTask =
      HeroicScanner::gogLaunchTask(result.games.at(1).installPath, result.games.at(1).appId);
  QVERIFY(launchTask.has_value());
  QVERIFY(launchTask->executablePath.endsWith(QStringLiteral("/gog-game/start.sh")));
  QCOMPARE(launchTask->arguments,
           QStringList({QStringLiteral("--profile"), QStringLiteral("couch mode")}));
  QCOMPARE(result.games.at(2).runner, QStringLiteral("nile"));
  QCOMPARE(result.games.at(2).title, QStringLiteral("Amazon Trail"));
  // Sideloaded games come from sideload_apps/library.json; uninstalled entries stay out.
  QCOMPARE(result.games.at(3).runner, QStringLiteral("sideload"));
  QCOMPARE(result.games.at(3).appId, QStringLiteral("j661Z9rpxqYRZSp45Jh92i"));
  QCOMPARE(result.games.at(3).title, QStringLiteral("Scott Pilgrim EX"));
  QCOMPARE(result.games.at(3).installPath, QStringLiteral("/home/user/Games/Scott"));
  QVERIFY(result.games.at(3).coverPath.contains(QStringLiteral("/images-cache/")));

  QTemporaryDir sideloadOnly;
  QVERIFY(sideloadOnly.isValid());
  const QString sideloadRoot = sideloadOnly.path() + QStringLiteral("/heroic");
  writeFile(
      sideloadRoot + QStringLiteral("/sideload_apps/library.json"),
      R"({"games":[{"runner":"sideload","app_name":"onlyGame","title":"Only Game","install":{"executable":"/games/only/game.exe","is_dlc":false},"folder_name":"","is_installed":true}]})");
  const HeroicScanResult sideload = HeroicScanner::scan({sideloadRoot});
  QCOMPARE(sideload.roots, QStringList({sideloadRoot}));
  QCOMPARE(sideload.games.size(), 1);
  QCOMPARE(sideload.games.at(0).installPath, QStringLiteral("/games/only"));
}

void CoreTests::gogScannerImportsLooseInstallsAndConfinesLaunchTasks() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/GOG Games");
  const QString game = root + QStringLiteral("/Signal Hill");
  writeFile(game + QStringLiteral("/goggame-12345.info"),
            R"({"name":"Signal Hill DLC","playTasks":[]})");
  writeFile(game + QStringLiteral("/goggame-98765.info"),
            R"({"name":"Signal Hill","playTasks":[{"type":"FileTask","isPrimary":true,"path":"bin\\game.exe","workingDir":"bin","arguments":"--safe \"two words\""}]})");
  writeFile(game + QStringLiteral("/bin/game.exe"), "game");

  const HeroicScanResult result = HeroicScanner::scan({root});
  QVERIFY(!result.incomplete);
  QVERIFY(!result.gogIncomplete);
  QVERIFY(result.warnings.isEmpty());
  QCOMPARE(result.roots, QStringList({root}));
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.at(0).appId, QStringLiteral("98765"));
  QCOMPARE(result.games.at(0).runner, QStringLiteral("gog-direct"));
  QCOMPARE(result.games.at(0).title, QStringLiteral("Signal Hill"));

  const QString outside = directory.path() + QStringLiteral("/outside.exe");
  writeFile(outside, "outside");
  QVERIFY(QFile::link(outside, game + QStringLiteral("/bin/linked.exe")));
  writeFile(game + QStringLiteral("/goggame-98765.info"),
            R"({"name":"Signal Hill","playTasks":[{"type":"FileTask","isPrimary":true,"path":"bin/linked.exe"}]})");
  QVERIFY(!HeroicScanner::gogLaunchTask(game, QStringLiteral("98765")).has_value());

  writeFile(game + QStringLiteral("/goggame-98765.info"),
            R"({"name":"Signal Hill","playTasks":[{"type":"FileTask","isPrimary":true,"path":"../escape.exe"}]})");
  QVERIFY(!HeroicScanner::gogLaunchTask(game, QStringLiteral("98765")).has_value());
  QVERIFY(!HeroicScanner::gogLaunchTask(game, QStringLiteral("98765;touch")).has_value());
}

void CoreTests::heroicModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/heroic");
  createHeroicFixture(root);
  HeroicGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 4);
  QCOMPARE(model.detectedPaths(), QStringList({root}));
  QVERIFY(model.lastScan() > 0);
  QVERIFY(model.heroicDetected());
  QVERIFY(!model.gogDetected());
  QCOMPARE(model.data(model.index(2), GameRoles::Source).toString(), QStringLiteral("Heroic"));
  QCOMPARE(model.data(model.index(1), GameRoles::AppId).toString(), QStringLiteral("EpicApp"));
  QCOMPARE(model.data(model.index(1), GameRoles::Hours).toInt(), 2);
  QVERIFY(model.data(model.index(1), GameRoles::Recent).toBool());
  QVERIFY(!model.data(model.index(0), GameRoles::Recent).toBool());
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 4);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
  HeroicGameModel reloaded(directory.path() + QStringLiteral("/omakade.sqlite3"));
  QCOMPARE(reloaded.detectedPaths(), QStringList({root}));
  QCOMPARE(reloaded.lastScan(), model.lastScan());
}

void CoreTests::malformedHeroicDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/heroic");
  createHeroicFixture(root);
  HeroicGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 4);
  writeFile(root + QStringLiteral("/legendaryConfig/legendary/installed.json"), "not json");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 4);
  QVERIFY(model.statusText().contains(QStringLiteral("kept cached results")));
}

void CoreTests::heroicAndGogScanFailuresAreIsolated() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString heroicRoot = directory.path() + QStringLiteral("/heroic");
  const QString gogRoot = directory.path() + QStringLiteral("/GOG Games");
  const QString directGame = gogRoot + QStringLiteral("/Direct Quest");
  createHeroicFixture(heroicRoot);
  writeFile(directGame + QStringLiteral("/goggame-98765.info"),
            R"({"name":"Direct Quest","playTasks":[{"type":"FileTask","isPrimary":true,"path":"start.sh"}]})");
  writeFile(directGame + QStringLiteral("/start.sh"), "#!/bin/sh\n");

  HeroicGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({heroicRoot, gogRoot});
  QCOMPARE(model.rowCount(), 5);
  QVERIFY(model.heroicDetected());
  QVERIFY(model.gogDetected());

  writeFile(heroicRoot + QStringLiteral("/legendaryConfig/legendary/installed.json"),
            "not json");
  model.refreshFromRoots({heroicRoot, gogRoot});
  QCOMPARE(model.rowCount(), 5);
  QVERIFY(model.statusText().contains(QStringLiteral("kept cached results")));

  createHeroicFixture(heroicRoot);
  writeFile(heroicRoot + QStringLiteral("/gog_store/installed.json"), "not json");
  model.refreshFromRoots({heroicRoot, gogRoot});
  QCOMPARE(model.rowCount(), 5);
  QVERIFY(model.statusText().contains(QStringLiteral("kept cached results")));

  createHeroicFixture(heroicRoot);
  writeFile(directGame + QStringLiteral("/goggame-98765.info"), "not json");
  model.refreshFromRoots({heroicRoot, gogRoot});
  QCOMPARE(model.rowCount(), 5);
  QVERIFY(model.statusText().contains(QStringLiteral("kept cached results")));
}

void CoreTests::coldManagedGogFailureDoesNotImportDirectGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/heroic");
  createHeroicFixture(root);
  writeFile(root + QStringLiteral("/gog_store/installed.json"), "not json");
  const HeroicScanResult result = HeroicScanner::scan({root});
  QVERIFY(result.managedGogIncomplete);
  for (const HeroicGameRecord& game : result.games) {
    QVERIFY(game.runner != QStringLiteral("gog-direct"));
  }
  HeroicGameModel model(directory.path() + QStringLiteral("/library.sqlite3"));
  model.refreshFromRoots({root});
  QVERIFY(!model.gogDetected());
  createHeroicFixture(root);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 4);
  QVERIFY(model.heroicDetected());
  QVERIFY(!model.gogDetected());
}

void CoreTests::removingLastDirectGogGameClearsCache() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/GOG Games");
  const QString game = root + QStringLiteral("/Direct Quest");
  writeFile(game + QStringLiteral("/goggame-98765.info"),
            R"({"name":"Direct Quest","playTasks":[{"type":"FileTask","isPrimary":true,"path":"start.sh"}]})");
  writeFile(game + QStringLiteral("/start.sh"), "#!/bin/sh\n");
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  HeroicGameModel model(database);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  model.refreshFromRoots({directory.path() + QStringLiteral("/missing")});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(QFile::remove(game + QStringLiteral("/goggame-98765.info")));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 0);
  QVERIFY(!model.gogDetected());
  HeroicGameModel reloaded(database);
  QCOMPARE(reloaded.rowCount(), 0);
}

void CoreTests::heroicLauncherBuildsSafeCommands() {
  const LaunchCommand native =
      GameLauncher::heroicCommand(QStringLiteral("EpicApp"), QStringLiteral("legendary"), false);
  QCOMPARE(native.program, QStringLiteral("heroic"));
  QCOMPARE(native.arguments.constFirst(), QStringLiteral("--no-gui"));
  QCOMPARE(native.arguments.constLast(),
           QStringLiteral("heroic://launch?appName=EpicApp&runner=legendary&gui=false"));
  const LaunchCommand flatpak =
      GameLauncher::heroicCommand(QStringLiteral("12345"), QStringLiteral("gog"), true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.at(1), QStringLiteral("com.heroicgameslauncher.hgl"));
  QVERIFY(!GameLauncher::heroicCommand(QStringLiteral("bad;id"), QStringLiteral("gog"), false)
               .isValid());
  QVERIFY(!GameLauncher::heroicCommand(QStringLiteral("good"), QStringLiteral("unknown"), false)
               .isValid());
  const LaunchCommand sideload = GameLauncher::heroicCommand(
      QStringLiteral("j661Z9rpxqYRZSp45Jh92i"), QStringLiteral("sideload"), false);
  QVERIFY(sideload.isValid());
  QVERIFY(sideload.arguments.constLast().contains(QStringLiteral("runner=sideload")));
}

void CoreTests::gogLauncherBuildsSafeCommands() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString nativeGame = directory.path() + QStringLiteral("/native");
  writeFile(nativeGame + QStringLiteral("/goggame-123.info"),
            R"({"playTasks":[{"type":"FileTask","isPrimary":true,"path":"start.sh","arguments":"--profile \"living room\""}]})");
  writeFile(nativeGame + QStringLiteral("/start.sh"), "#!/bin/sh\n");
  const LaunchCommand native =
      GameLauncher::gogCommand(QStringLiteral("123"), nativeGame);
  QVERIFY(native.program.endsWith(QStringLiteral("/native/start.sh")));
  QCOMPARE(native.arguments,
           QStringList({QStringLiteral("--profile"), QStringLiteral("living room")}));

  const QString windowsGame = directory.path() + QStringLiteral("/windows");
  writeFile(windowsGame + QStringLiteral("/goggame-456.info"),
            R"({"playTasks":[{"type":"FileTask","isPrimary":true,"path":"game.exe","arguments":"-windowed"}]})");
  writeFile(windowsGame + QStringLiteral("/game.exe"), "game");
  const QString prefix = directory.path() + QStringLiteral("/prefix");
  const LaunchCommand windows =
      GameLauncher::gogCommand(QStringLiteral("456"), windowsGame, prefix);
  QCOMPARE(windows.program, QStringLiteral("env"));
  QCOMPARE(windows.arguments.at(0), QStringLiteral("WINEPREFIX=%1").arg(prefix));
  QCOMPARE(windows.arguments.at(1), QStringLiteral("GAMEID=umu-default"));
  QCOMPARE(windows.arguments.at(2), QStringLiteral("STORE=gog"));
  QCOMPARE(windows.arguments.at(3), QStringLiteral("umu-run"));
  QVERIFY(windows.arguments.at(4).endsWith(QStringLiteral("/windows/game.exe")));
  QCOMPARE(windows.arguments.at(5), QStringLiteral("-windowed"));
  QVERIFY(!GameLauncher::gogCommand(QStringLiteral("456;touch"), windowsGame).isValid());
}

void CoreTests::faugusScannerImportsLaunchableGamesAndArtwork() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString nativeRoot = directory.path() + QStringLiteral("/faugus-launcher");
  const QString flatpakRoot =
      directory.path() +
      QStringLiteral("/.var/app/io.github.Faugus.faugus-launcher/data/faugus-launcher");
  createFaugusFixture(nativeRoot);
  createFaugusFixture(flatpakRoot);

  const FaugusScanResult result = FaugusScanner::scan({nativeRoot, flatpakRoot});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.roots, QStringList({nativeRoot, flatpakRoot}));
  QCOMPARE(result.games.size(), 3);
  QCOMPARE(result.games.at(0).gameId, QStringLiteral("signal-hill"));
  QCOMPARE(result.games.at(0).title, QStringLiteral("Signal Hill"));
  QCOMPARE(result.games.at(0).runner, QStringLiteral("GE-Proton"));
  QCOMPARE(result.games.at(0).playtimeSeconds, 7200);
  QVERIFY(result.games.at(0).executablePath.startsWith(QDir::homePath()));
  QVERIFY(result.games.at(0).coverPath.endsWith(QStringLiteral("signal-hill.png")));
  QVERIFY(result.games.at(0).heroPath.endsWith(QStringLiteral("signal-hill.png")));
  QVERIFY(!result.games.at(0).flatpak);
  QVERIFY(result.games.at(1).coverPath.endsWith(QStringLiteral("linux-tool.png")));
  QCOMPARE(result.games.at(2).gameId, QStringLiteral("pokémon-外伝"));
}

void CoreTests::faugusModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/faugus-launcher");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createFaugusFixture(root);

  FaugusGameModel model(database);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 3);
  QCOMPARE(model.detectedPaths(), QStringList({root}));
  QVERIFY(model.lastScan() > 0);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("Faugus"));
  QCOMPARE(model.data(model.index(2), GameRoles::Hours).toInt(), 2);
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
  writeFile(root + QStringLiteral("/games.json"), "[]");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 0);
  createFaugusFixture(root);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());

  FaugusGameModel reloaded(database);
  QCOMPARE(reloaded.detectedPaths(), QStringList({root}));
  QCOMPARE(reloaded.lastScan(), model.lastScan());
}

void CoreTests::malformedFaugusDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/faugus-launcher");
  createFaugusFixture(root);
  FaugusGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 3);
  writeFile(root + QStringLiteral("/games.json"), "not json");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Faugus scan interrupted")));
}

void CoreTests::faugusLauncherBuildsSafeCommands() {
  const LaunchCommand native = GameLauncher::faugusCommand(QStringLiteral("signal-hill"), false);
  QCOMPARE(native.program, QStringLiteral("faugus-launcher"));
  QCOMPARE(native.arguments,
           QStringList({QStringLiteral("--game"), QStringLiteral("signal-hill")}));
  const LaunchCommand flatpak = GameLauncher::faugusCommand(QStringLiteral("signal-hill"), true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments,
           QStringList({QStringLiteral("run"),
                        QStringLiteral("--command=/app/bin/faugus-launcher"),
                        QStringLiteral("io.github.Faugus.faugus-launcher"),
                        QStringLiteral("--game"), QStringLiteral("signal-hill")}));
  QVERIFY(!GameLauncher::faugusCommand(QStringLiteral("bad;id"), false).isValid());
  QVERIFY(GameLauncher::faugusCommand(QStringLiteral("pokémon-外伝"), false).isValid());
  QVERIFY(!GameLauncher::faugusCommand(QStringLiteral("../escape"), false).isValid());
}

void CoreTests::launcherRefreshesRunAsynchronously() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const bool dataHomeWasSet = qEnvironmentVariableIsSet("XDG_DATA_HOME");
  const bool configHomeWasSet = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
  const QByteArray previousDataHome = qgetenv("XDG_DATA_HOME");
  const QByteArray previousConfigHome = qgetenv("XDG_CONFIG_HOME");
  const auto restoreEnvironment = qScopeGuard([&] {
    if (dataHomeWasSet) {
      qputenv("XDG_DATA_HOME", previousDataHome);
    } else {
      qunsetenv("XDG_DATA_HOME");
    }
    if (configHomeWasSet) {
      qputenv("XDG_CONFIG_HOME", previousConfigHome);
    } else {
      qunsetenv("XDG_CONFIG_HOME");
    }
  });
  const QString dataHome = directory.path() + QStringLiteral("/data");
  const QString configHome = directory.path() + QStringLiteral("/config");
  qputenv("XDG_DATA_HOME", dataHome.toUtf8());
  qputenv("XDG_CONFIG_HOME", configHome.toUtf8());
  const auto restoreCacheHome = redirectCacheHome(directory.path() + QStringLiteral("/cache"));
  Q_UNUSED(restoreCacheHome);
  createLutrisFixture(dataHome + QStringLiteral("/lutris"));
  createHeroicFixture(configHome + QStringLiteral("/heroic"));
  createFaugusFixture(dataHome + QStringLiteral("/faugus-launcher"));
  createBattleNetFixture(directory.path() + QStringLiteral("/home/.wine"));
  const bool homeWasSet = qEnvironmentVariableIsSet("HOME");
  const QByteArray previousHome = qgetenv("HOME");
  qputenv("HOME", QByteArray(directory.path().toUtf8() + "/home"));
  const auto restoreHome = qScopeGuard([&] {
    if (homeWasSet) {
      qputenv("HOME", previousHome);
    } else {
      qunsetenv("HOME");
    }
  });

  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  LutrisGameModel lutris(database);
  HeroicGameModel heroic(database);
  FaugusGameModel faugus(database);
  BattleNetGameModel battlenet(database);
  lutris.refresh();
  heroic.refresh();
  faugus.refresh();
  battlenet.refresh();
  QCOMPARE(lutris.statusText(), QStringLiteral("Scanning Lutris library"));
  QCOMPARE(heroic.statusText(), QStringLiteral("Scanning Heroic and GOG libraries"));
  QCOMPARE(faugus.statusText(), QStringLiteral("Scanning Faugus library"));
  QCOMPARE(battlenet.statusText(), QStringLiteral("Scanning Battle.net library"));
  QVERIFY(battlenet.scanning());
  QTRY_COMPARE_WITH_TIMEOUT(lutris.rowCount(), 1, 3000);
  QTRY_COMPARE_WITH_TIMEOUT(heroic.rowCount(), 4, 3000);
  QTRY_COMPARE_WITH_TIMEOUT(faugus.rowCount(), 3, 3000);
  QTRY_COMPARE_WITH_TIMEOUT(battlenet.rowCount(), 3, 3000);
  QTRY_VERIFY_WITH_TIMEOUT(!battlenet.scanning(), 3000);
}

void CoreTests::absentLaunchersPersistEmptySourcePaths() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  {
    SteamGameModel model(database);
    model.refreshFromRoots({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    LutrisGameModel model(database);
    model.refreshFromDatabases({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    HeroicGameModel model(database);
    model.refreshFromRoots({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    FaugusGameModel model(database);
    model.refreshFromRoots({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    RetroArchGameModel model(database);
    model.refreshFromRoots({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    Pcsx2GameModel model(database);
    model.refreshFromRoots({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    RyujinxGameModel model(database);
    model.refreshFromRoots({});
    QVERIFY(model.errorText().isEmpty());
  }
  {
    BattleNetGameModel model(database);
    model.refreshFromPrefixes({});
    QVERIFY(model.errorText().isEmpty());
  }

  const QString connection = QStringLiteral("empty-source-paths-") + QUuid::createUuid().toString();
  {
    QSqlDatabase stored = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    stored.setDatabaseName(database);
    QVERIFY(stored.open());
    QSqlQuery query(stored);
    QVERIFY(query.exec(QStringLiteral(
        "SELECT COUNT(*) FROM source_state WHERE source IN "
        "('lutris', 'heroic', 'faugus', 'retroarch', 'pcsx2', 'ryujinx', 'battlenet') AND paths = '' AND paths "
        "IS NOT NULL")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 7);
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::retroArchScannerImportsPlaylistsArtworkAndRuntime() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  const QString flatpakRoot =
      directory.path() + QStringLiteral("/.var/app/org.libretro.RetroArch/config/retroarch");
  createRetroArchFixture(root);
  createRetroArchFixture(flatpakRoot);

  const RetroArchScanResult result = RetroArchScanner::scan({root, flatpakRoot});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.roots, QStringList({root, flatpakRoot}));
  QCOMPARE(result.games.size(), 4);
  const auto sonic = std::find_if(result.games.cbegin(), result.games.cend(), [](const auto& game) {
    return game.title == QStringLiteral("Sonic & Tails") && !game.flatpak;
  });
  QVERIFY(sonic != result.games.cend());
  QCOMPARE(sonic->coreName, QStringLiteral("Genesis Plus GX"));
  QVERIFY(sonic->corePath.endsWith(QStringLiteral("genesis_plus_gx_libretro.so")));
  QVERIFY(sonic->coverPath.endsWith(QStringLiteral("Sonic _ Tails.png")));
  QVERIFY(sonic->heroPath.endsWith(QStringLiteral("Sonic _ Tails.png")));
  QCOMPARE(sonic->playtimeSeconds, 45296);
  QVERIFY(sonic->lastPlayed > 0);
  const auto unassigned =
      std::find_if(result.games.cbegin(), result.games.cend(),
                   [](const auto& game) { return game.title == QStringLiteral("Unassigned"); });
  QVERIFY(unassigned != result.games.cend());
  QVERIFY(unassigned->corePath.isEmpty());
  QCOMPARE(std::count_if(result.games.cbegin(), result.games.cend(),
                         [](const auto& game) { return game.flatpak; }),
           2);

  writeFile(root + QStringLiteral("/playlists/logs/Genesis Plus GX/Sonic & Tails.lrtl"),
            R"({"runtime":"9223372036854775807:00:00"})");
  const RetroArchScanResult hostileRuntime = RetroArchScanner::scan({root});
  const auto safeSonic =
      std::find_if(hostileRuntime.games.cbegin(), hostileRuntime.games.cend(),
                   [](const auto& game) { return game.title == QStringLiteral("Sonic & Tails"); });
  QVERIFY(safeSonic != hostileRuntime.games.cend());
  QCOMPARE(safeSonic->playtimeSeconds, 0);
}

void CoreTests::retroArchScannerResolvesFlatpakPathsAndCoreNames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString appDirectory =
      directory.path() + QStringLiteral("/.var/app/org.libretro.RetroArch");
  const QString root = appDirectory + QStringLiteral("/config/retroarch");
  const QString archive = directory.path() + QStringLiteral("/roms/Sonic Pack.zip");
  const QString snes = directory.path() + QStringLiteral("/roms/Yoshi`s Island.sfc");
  writeFile(archive, "zip");
  writeFile(snes, "rom");
  // The Flatpak writes sandbox paths into its config; they only exist inside the sandbox.
  writeFile(root + QStringLiteral("/retroarch.cfg"),
            "playlist_directory = \"/var/config/retroarch/playlists\"\n"
            "thumbnails_directory = \"/var/config/retroarch/thumbnails\"\n"
            "runtime_log_directory = \"/var/config/retroarch/playlists/logs\"\n"
            "libretro_info_path = \"/var/config/retroarch/cores\"\n");
  writeFile(
      root + QStringLiteral("/cores/genesis_plus_gx_libretro.info"),
      "display_name = \"Sega - MS/GG/MD/CD (Genesis Plus GX)\"\ncorename = \"Genesis Plus GX\"\n");
  writeFile(
      root + QStringLiteral("/playlists/Sega - Mega Drive.lpl"),
      QStringLiteral(
          R"json({"version":"1.5","default_core_path":"DETECT","default_core_name":"DETECT","items":[{"path":"%1#Sonic.bin","label":"Sonic","core_path":"/var/config/retroarch/cores/genesis_plus_gx_libretro.so","core_name":"Sega - MS/GG/MD/CD (Genesis Plus GX)","db_name":"Sega - Mega Drive.lpl"}]})json")
          .arg(archive)
          .toUtf8());
  writeFile(
      root + QStringLiteral("/playlists/Nintendo - SNES.lpl"),
      QStringLiteral(
          R"json({"version":"1.5","default_core_path":"DETECT","default_core_name":"DETECT","items":[{"path":"%1","label":"Yoshi`s Island","core_path":"/var/config/retroarch/cores/snes9x_libretro.so","core_name":"Nintendo - SNES / SFC (Snes9x)","db_name":"Nintendo - SNES.lpl"}]})json")
          .arg(snes)
          .toUtf8());
  writeFile(root + QStringLiteral("/playlists/logs/Genesis Plus GX/Sonic.lrtl"),
            R"({"version":"1.0","runtime":"01:00:00","last_played":"2026-08-30 19:45:10"})");
  writeFile(root + QStringLiteral("/playlists/logs/Snes9x/Yoshi`s Island.lrtl"),
            R"({"version":"1.0","runtime":"02:00:00","last_played":"2026-08-30 19:45:10"})");
  writeFile(root + QStringLiteral("/thumbnails/Nintendo - SNES/Named_Boxarts/Yoshi_s Island.png"),
            "cover");

  QCOMPARE(RetroArchScanner::discoverRoots().contains(root), false);
  const RetroArchScanResult result = RetroArchScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.roots, QStringList({root}));
  QCOMPARE(result.games.size(), 2);
  const auto sonic = std::find_if(result.games.cbegin(), result.games.cend(), [](const auto& game) {
    return game.title == QStringLiteral("Sonic");
  });
  QVERIFY(sonic != result.games.cend());
  QVERIFY(sonic->flatpak);
  QCOMPARE(sonic->playtimeSeconds, 3600);
  const auto yoshi = std::find_if(result.games.cbegin(), result.games.cend(), [](const auto& game) {
    return game.title == QStringLiteral("Yoshi`s Island");
  });
  QVERIFY(yoshi != result.games.cend());
  QCOMPARE(yoshi->playtimeSeconds, 7200);
  QVERIFY(yoshi->coverPath.endsWith(QStringLiteral("Yoshi_s Island.png")));
}

void CoreTests::retroArchModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createRetroArchFixture(root);
  RetroArchGameModel model(database);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 2);
  QCOMPARE(model.detectedPaths(), QStringList({root}));
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromRoots({root});
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
  RetroArchGameModel reloaded(database);
  QCOMPARE(reloaded.rowCount(), 2);
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
}

void CoreTests::malformedRetroArchDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  createRetroArchFixture(root);
  RetroArchGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 2);
  writeFile(root + QStringLiteral("/playlists/Nintendo.lpl"), "not json");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(model.statusText().startsWith(QStringLiteral("RetroArch scan interrupted")));
}

void CoreTests::retroArchLauncherBuildsSafeCommands() {
  const QString content = QStringLiteral("/games/Sonic & Tails.bin");
  const QString core = QStringLiteral("/cores/genesis_plus_gx_libretro.so");
  const LaunchCommand native = GameLauncher::retroArchCommand(content, core, false);
  QCOMPARE(native.program, QStringLiteral("retroarch"));
  // A game started from a launcher fills the screen, whatever the emulator is set to.
  QCOMPARE(native.arguments,
           QStringList({QStringLiteral("--fullscreen"), QStringLiteral("-L"), core, content}));
  const LaunchCommand flatpak = GameLauncher::retroArchCommand(content, core, true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments,
           QStringList({QStringLiteral("run"), QStringLiteral("org.libretro.RetroArch"),
                        QStringLiteral("--fullscreen"), QStringLiteral("-L"), core, content}));
  QVERIFY(!GameLauncher::retroArchCommand(content, QStringLiteral("DETECT"), false).isValid());
  QVERIFY(!GameLauncher::retroArchCommand({}, core, false).isValid());
  const LaunchCommand playlist =
      GameLauncher::resolvedCartridgeCommand(content, core, false, true, QStringLiteral("snes9x"),
                                             QStringLiteral("/cores/snes9x_libretro.so"));
  QCOMPARE(playlist.program, QStringLiteral("retroarch"));
  QCOMPARE(playlist.arguments.constLast(), content);

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString archive = directory.path() + QStringLiteral("/games.zip");
  writeFile(archive, "archive");
  GameLauncher launcher;
  QVERIFY(!launcher.launch(QStringLiteral("RetroArch"), QStringLiteral("id"), false, {},
                           archive + QStringLiteral("#Sonic.unknown"), {}));
  QVERIFY(!launcher.lastError().startsWith(QStringLiteral("The installed files are missing.")));
}

void CoreTests::retroArchLaunchLeavesHomeToTheGuide() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QByteArray previousConfig = qgetenv("XDG_CONFIG_HOME"), previousData = qgetenv("XDG_DATA_HOME");
  const QByteArray previousPath = qgetenv("PATH");
  const auto restore = qScopeGuard([&] {
    qputenv("XDG_CONFIG_HOME", previousConfig); qputenv("XDG_DATA_HOME", previousData);
    qputenv("PATH", previousPath);
  });
  qputenv("XDG_CONFIG_HOME", directory.filePath(QStringLiteral("config")).toUtf8());
  qputenv("XDG_DATA_HOME", directory.filePath(QStringLiteral("data")).toUtf8());
  const auto restoreCache = redirectCacheHome(directory.filePath(QStringLiteral("cache")));
  Q_UNUSED(restoreCache);
  // A stand-in RetroArch that records the arguments it was started with.
  const QString bin = directory.filePath(QStringLiteral("bin"));
  QVERIFY(QDir().mkpath(bin));
  const QString recorded = directory.filePath(QStringLiteral("args"));
  writeFile(bin + QStringLiteral("/retroarch"),
            QStringLiteral("#!/bin/sh\nprintf '%s\\n' \"$@\" > '%1.tmp' && mv '%1.tmp' '%1'\n").arg(recorded).toUtf8());
  QVERIFY(QFile::setPermissions(bin + QStringLiteral("/retroarch"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  qputenv("PATH", bin.toUtf8() + ':' + previousPath);
  QVERIFY(QDir().mkpath(directory.filePath(QStringLiteral("config/retroarch"))));
  writeFile(directory.filePath(QStringLiteral("config/retroarch/retroarch.cfg")), "input_menu_toggle_btn = \"nul\"\n");
  QVERIFY(QDir().mkpath(directory.filePath(QStringLiteral("config/retroarch/autoconfig/udev"))));
  writeFile(directory.filePath(QStringLiteral("config/retroarch/autoconfig/udev/pad.cfg")), "input_menu_toggle_btn = \"8\"\n");
  const QString content = directory.filePath(QStringLiteral("GoldenEye 007 (USA).z64"));
  const QString core = directory.filePath(QStringLiteral("mupen64plus_next_libretro.so"));
  writeFile(content, "rom");
  writeFile(core, "core");
  const auto launched = [&] {
    QFile file(recorded);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList{};
  };

  GameLauncher launcher;
  bool owned = false;
  launcher.setRetroArchHomeOwner([&owned] { return owned; });
  QVERIFY2(launcher.launch(QStringLiteral("RetroArch"), QStringLiteral("id"), false, {}, content, core),
           qPrintable(launcher.lastError()));
  QTRY_VERIFY(!launched().isEmpty());
  QVERIFY(!launched().contains(QStringLiteral("--appendconfig")));
  QFile::remove(recorded);

  owned = true;
  QVERIFY2(launcher.launch(QStringLiteral("RetroArch"), QStringLiteral("id"), false, {}, content, core),
           qPrintable(launcher.lastError()));
  QTRY_VERIFY(!launched().isEmpty());
  const QStringList arguments = launched();
  const int at = arguments.indexOf(QStringLiteral("--appendconfig"));
  QCOMPARE(at, 0);
  QCOMPARE(arguments.value(1), directory.filePath(QStringLiteral("cache/omakade/retroarch-home.cfg")));
  QCOMPARE(arguments.constLast(), content);
}

void CoreTests::battleNetScannerImportsInstalledGamesAndArtwork() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString prefix = directory.path() + QStringLiteral("/wine");
  createBattleNetFixture(prefix);

  const BattleNetScanResult result = BattleNetScanner::scan({prefix});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.prefixes, QStringList({QDir::cleanPath(prefix)}));
  QCOMPARE(result.games.size(), 3);
  QCOMPARE(result.games.at(0).productId, QStringLiteral("wow"));
  QCOMPARE(result.games.at(0).title, QStringLiteral("World of Warcraft"));
  QCOMPARE(result.games.at(0).launchCode, QStringLiteral("WoW"));
  QCOMPARE(result.games.at(0).runner, QStringLiteral("wine"));
  QCOMPARE(result.games.at(0).lastPlayed, 1700000000);
  QVERIFY(result.games.at(0).coverPath.endsWith(QStringLiteral("cover.png")));
  QCOMPARE(result.games.at(1).productId, QStringLiteral("pro"));
  QCOMPARE(result.games.at(1).title, QStringLiteral("Overwatch 2"));
  QCOMPARE(result.games.at(1).lastPlayed, 1700001000);
  QVERIFY(result.games.at(1).heroPath.endsWith(QStringLiteral("library_hero.jpg")));
  QCOMPARE(result.games.at(2).productId, QStringLiteral("custom_mod"));
  QCOMPARE(result.games.at(2).title, QStringLiteral("Custom mod"));
  QVERIFY(result.games.at(2).coverPath.isEmpty());
  QVERIFY(result.games.at(0).gameId.contains(QStringLiteral("wow@")));
  QVERIFY(result.games.at(0).gameId != result.games.at(0).productId);
  QVERIFY(BattleNetScanner::isToolProduct(QStringLiteral("agent")));
  QVERIFY(BattleNetScanner::isToolProduct(QStringLiteral("bna")));
  QVERIFY(!BattleNetScanner::isToolProduct(QStringLiteral("wow")));
  QCOMPARE(BattleNetScanner::slugForProduct(QStringLiteral("hero")),
           QStringLiteral("heroes-of-the-storm"));
  QCOMPARE(BattleNetScanner::coverUrl(QStringLiteral("hero")).toString(),
           QStringLiteral("https://lutris.net/games/cover/heroes-of-the-storm.jpg"));
  QCOMPARE(BattleNetScanner::heroUrl(QStringLiteral("hero")).toString(),
           QStringLiteral("https://lutris.net/games/banner/heroes-of-the-storm.jpg"));
  QVERIFY(BattleNetScanner::coverUrl(QStringLiteral("custom_mod")).isEmpty());

  bool ok = false;
  const QVector<BattleNetProductInstall> decoded = BattleNetScanner::decodeProductDb(
      BattleNetScanner::encodeProductDb({{QStringLiteral("wow"), QStringLiteral("wow"),
                                          QStringLiteral("C:\\Games\\WoW"), true, true}}),
      &ok);
  QVERIFY(ok);
  QCOMPARE(decoded.size(), 1);
  QCOMPARE(decoded.at(0).productCode, QStringLiteral("wow"));
  QCOMPARE(decoded.at(0).installPath, QStringLiteral("C:\\Games\\WoW"));
  QVERIFY(decoded.at(0).installed);
}

void CoreTests::battleNetScannerDiscoversKnownPrefixes() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const bool homeWasSet = qEnvironmentVariableIsSet("HOME");
  const bool dataHomeWasSet = qEnvironmentVariableIsSet("XDG_DATA_HOME");
  const QByteArray previousHome = qgetenv("HOME");
  const QByteArray previousDataHome = qgetenv("XDG_DATA_HOME");
  const auto restoreEnvironment = qScopeGuard([&] {
    if (homeWasSet) {
      qputenv("HOME", previousHome);
    } else {
      qunsetenv("HOME");
    }
    if (dataHomeWasSet) {
      qputenv("XDG_DATA_HOME", previousDataHome);
    } else {
      qunsetenv("XDG_DATA_HOME");
    }
  });
  const QString home = directory.path() + QStringLiteral("/home");
  const QString data = directory.path() + QStringLiteral("/data");
  qputenv("HOME", home.toUtf8());
  qputenv("XDG_DATA_HOME", data.toUtf8());

  createBattleNetFixture(home + QStringLiteral("/.wine"));
  createBattleNetFixture(data + QStringLiteral("/wineprefixes/bnet"));
  createBattleNetFixture(data + QStringLiteral("/bottles/bottles/Wow"));
  writeFile(data + QStringLiteral("/bottles/bottles/Wow/bottle.yml"), "Name: Wow\n");
  createBattleNetFixture(home + QStringLiteral("/Games/battlenet"));
  writeFile(home + QStringLiteral("/Games/battlenet/version"), "GE-Proton11-6\n");
  QVERIFY(QFile::link(home + QStringLiteral("/Games/battlenet"),
                      home + QStringLiteral("/Games/battlenet/pfx")));
  const QString steamRoot = home + QStringLiteral("/.local/share/Steam");
  createBattleNetFixture(steamRoot + QStringLiteral("/steamapps/compatdata/4242/pfx"));
  writeFile(steamRoot + QStringLiteral("/steamapps/compatdata/4242/version"), "9.0\n");
  writeFile(steamRoot + QStringLiteral("/steamapps/libraryfolders.vdf"),
            "\"libraryfolders\"\n{\n\"0\" { \"path\" \"" + steamRoot.toUtf8() + "\" }\n}\n");

  const QStringList prefixes = BattleNetScanner::discoverPrefixes();
  QVERIFY(prefixes.contains(QDir::cleanPath(home + QStringLiteral("/.wine"))));
  QVERIFY(prefixes.contains(QDir::cleanPath(data + QStringLiteral("/wineprefixes/bnet"))));
  QVERIFY(prefixes.contains(QDir::cleanPath(data + QStringLiteral("/bottles/bottles/Wow"))));
  QVERIFY(prefixes.contains(QDir::cleanPath(home + QStringLiteral("/Games/battlenet"))));
  QVERIFY(prefixes.contains(
      QDir::cleanPath(steamRoot + QStringLiteral("/steamapps/compatdata/4242/pfx"))));

  const BattleNetScanResult bottles =
      BattleNetScanner::scan({data + QStringLiteral("/bottles/bottles/Wow")});
  QCOMPARE(bottles.games.at(0).runner, QStringLiteral("bottles"));
  const BattleNetScanResult proton =
      BattleNetScanner::scan({steamRoot + QStringLiteral("/steamapps/compatdata/4242/pfx")});
  QCOMPARE(proton.games.at(0).runner, QStringLiteral("proton"));
  const BattleNetScanResult omarchy =
      BattleNetScanner::scan({home + QStringLiteral("/Games/battlenet")});
  QCOMPARE(omarchy.games.at(0).runner, QStringLiteral("proton"));
}

void CoreTests::battleNetScannerKeepsInstallsFromSeparatePrefixes() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString first = directory.path() + QStringLiteral("/wine");
  const QString second = directory.path() + QStringLiteral("/proton/pfx");
  createBattleNetFixture(first);
  createBattleNetFixture(second);
  writeFile(directory.path() + QStringLiteral("/proton/version"), "9.0\n");

  const BattleNetScanResult result = BattleNetScanner::scan({first, second});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 6);
  QStringList wowIds;
  for (const BattleNetGameRecord& game : result.games) {
    if (game.productId == QStringLiteral("wow")) {
      wowIds.append(game.gameId);
    }
  }
  QCOMPARE(wowIds.size(), 2);
  QVERIFY(wowIds.at(0) != wowIds.at(1));
  QCOMPARE(BattleNetScanner::productCodeFromId(wowIds.at(0)), QStringLiteral("wow"));
}

void CoreTests::battleNetModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto restoreCacheHome = redirectCacheHome(directory.path() + QStringLiteral("/cache"));
  Q_UNUSED(restoreCacheHome);
  const QString prefix = directory.path() + QStringLiteral("/wine");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createBattleNetFixture(prefix);

  BattleNetGameModel model(database);
  model.refreshFromPrefixes({prefix});
  QCOMPARE(model.rowCount(), 3);
  QCOMPARE(model.detectedPaths(), QStringList({QDir::cleanPath(prefix)}));
  QVERIFY(model.lastScan() > 0);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(),
           QStringLiteral("Battle.net"));
  QCOMPARE(model.data(model.index(0), GameRoles::Runner).toString(), QStringLiteral("wine"));
  QCOMPARE(model.data(model.index(0), GameRoles::LaunchTarget).toString(),
           QDir::cleanPath(prefix));
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromPrefixes({prefix});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());

  BattleNetGameModel reloaded(database);
  QCOMPARE(reloaded.detectedPaths(), QStringList({QDir::cleanPath(prefix)}));
  QCOMPARE(reloaded.lastScan(), model.lastScan());
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());

  // Issue #27: a rescan must repair the runner cached by 1.5.0 without losing
  // the user's state or duplicating games in an Omarchy-style Proton prefix.
  writeFile(prefix + QStringLiteral("/version"), "GE-Proton11-6\n");
  QVERIFY(QFile::link(prefix, prefix + QStringLiteral("/pfx")));
  reloaded.refreshFromPrefixes({prefix});
  QCOMPARE(reloaded.rowCount(), 3);
  for (int row = 0; row < reloaded.rowCount(); ++row) {
    QCOMPARE(reloaded.data(reloaded.index(row), GameRoles::Runner).toString(),
             QStringLiteral("proton"));
  }
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Hidden).toBool());
  BattleNetGameModel repaired(database);
  QCOMPARE(repaired.data(repaired.index(0), GameRoles::Runner).toString(),
           QStringLiteral("proton"));
}

void CoreTests::battleNetModelMigratesLegacyRowsSafely() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto restoreCacheHome = redirectCacheHome(directory.path() + QStringLiteral("/cache"));
  Q_UNUSED(restoreCacheHome);
  const QString databasePath = directory.path() + QStringLiteral("/omakade.sqlite3");
  const QString connection = QStringLiteral("battlenet-legacy-migration");
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE battlenet_games (product_id TEXT, name TEXT NOT NULL, launch_code TEXT, "
        "install_path TEXT, wine_prefix TEXT, runner TEXT, cover_path TEXT, hero_path TEXT, "
        "last_played INTEGER NOT NULL DEFAULT 0, flatpak INTEGER NOT NULL DEFAULT 0, favorite "
        "INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT "
        "NULL)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO battlenet_games VALUES "
        "('wow', 'World of Warcraft', 'WoW', '/games/wow', '', 'wine', '', '', 0, 0, 1, 0, 1), "
        "('wow', 'Duplicate', 'WoW', '/games/duplicate', '', 'wine', '', '', 0, 0, 0, 1, 1), "
        "('hero', 'Heroes of the Storm', 'Hero', '/games/hero', '', 'wine', '', '', 0, 0, 0, 0, 1)")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  BattleNetGameModel model(databasePath);
  QCOMPARE(model.rowCount(), 2);
  bool favoritePreserved = false;
  for (int row = 0; row < model.rowCount(); ++row) {
    favoritePreserved = favoritePreserved ||
                        model.data(model.index(row), GameRoles::Favorite).toBool();
  }
  QVERIFY(favoritePreserved);

  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = "
        "'battlenet_games_legacy'")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 0);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::malformedBattleNetDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto restoreCacheHome = redirectCacheHome(directory.path() + QStringLiteral("/cache"));
  Q_UNUSED(restoreCacheHome);
  const QString prefix = directory.path() + QStringLiteral("/wine");
  createBattleNetFixture(prefix);
  BattleNetGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromPrefixes({prefix});
  QCOMPARE(model.rowCount(), 3);
  const QStringList detectedPaths = model.detectedPaths();
  writeFile(prefix + QStringLiteral("/drive_c/ProgramData/Battle.net/Agent/product.db"),
            "not protobuf");
  model.refreshFromPrefixes({prefix});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.battleNetDetected());
  QCOMPARE(model.detectedPaths(), detectedPaths);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Battle.net scan interrupted")));
}

void CoreTests::oversizedBattleNetDatabaseDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto restoreCacheHome = redirectCacheHome(directory.path() + QStringLiteral("/cache"));
  Q_UNUSED(restoreCacheHome);
  const QString prefix = directory.path() + QStringLiteral("/wine");
  createBattleNetFixture(prefix);
  BattleNetGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromPrefixes({prefix});
  QCOMPARE(model.rowCount(), 3);
  const QStringList detectedPaths = model.detectedPaths();
  QFile productDb(prefix + QStringLiteral("/drive_c/ProgramData/Battle.net/Agent/product.db"));
  QVERIFY(productDb.resize(16LL * 1024 * 1024 + 1));
  model.refreshFromPrefixes({prefix});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.battleNetDetected());
  QCOMPARE(model.detectedPaths(), detectedPaths);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Battle.net scan interrupted")));
}

void CoreTests::battleNetLauncherBuildsSafeCommands() {
  const QString prefix = QStringLiteral("/tmp/omakade-bnet");
  const LaunchCommand wine =
      GameLauncher::battleNetCommand(QStringLiteral("wow"), prefix, QStringLiteral("wine"), false);
  QCOMPARE(wine.program, QStringLiteral("wine"));
  QCOMPARE(wine.arguments.constLast(), QStringLiteral("--exec=launch WoW"));
  QVERIFY(wine.arguments.constFirst().contains(QStringLiteral("Battle.net.exe")));
  QTemporaryDir bottlesDir;
  QVERIFY(bottlesDir.isValid());
  const QString bottlesPrefix = bottlesDir.path() + QStringLiteral("/folder-name");
  writeFile(bottlesPrefix + QStringLiteral("/bottle.yml"), "Name: Actual Bottle\n");
  const LaunchCommand bottles = GameLauncher::battleNetCommand(
      QStringLiteral("pro"), bottlesPrefix, QStringLiteral("bottles"), false);
  QCOMPARE(bottles.program, QStringLiteral("bottles-cli"));
  const int bottleFlag = bottles.arguments.indexOf(QStringLiteral("-b"));
  QVERIFY(bottleFlag >= 0);
  QCOMPARE(bottles.arguments.at(bottleFlag + 1), QStringLiteral("Actual Bottle"));
  QCOMPARE(bottles.arguments.constLast(), QStringLiteral("--exec=launch Pro"));
  const QString scopedId =
      BattleNetScanner::gameIdFor(QStringLiteral("wow"), prefix);
  const LaunchCommand scoped =
      GameLauncher::battleNetCommand(scopedId, prefix, QStringLiteral("wine"), false);
  QVERIFY(scoped.isValid());
  QCOMPARE(scoped.arguments.constLast(), QStringLiteral("--exec=launch WoW"));
  const LaunchCommand proton = GameLauncher::battleNetCommand(
      QStringLiteral("s2"), prefix, QStringLiteral("proton"), false);
  QCOMPARE(proton.program, QStringLiteral("env"));
  QCOMPARE(proton.arguments.at(0), QStringLiteral("WINEPREFIX=%1").arg(prefix));
  QCOMPARE(proton.arguments.at(1), QStringLiteral("umu-run"));
  QVERIFY(proton.arguments.at(2).contains(QStringLiteral("Battle.net.exe")));
  QCOMPARE(proton.arguments.constLast(), QStringLiteral("--exec=launch S2"));
  QTemporaryDir omarchyPrefixDir;
  QVERIFY(omarchyPrefixDir.isValid());
  const QString omarchyPrefix = omarchyPrefixDir.path() + QStringLiteral("/battlenet");
  createBattleNetFixture(omarchyPrefix);
  writeFile(omarchyPrefix + QStringLiteral("/version"), "GE-Proton11-6\n");
  const LaunchCommand omarchy = GameLauncher::battleNetCommand(
      QStringLiteral("wow"), omarchyPrefix, QStringLiteral("proton"), false);
  QCOMPARE(omarchy.program, QStringLiteral("env"));
  QVERIFY(omarchy.arguments.contains(QStringLiteral("GAMEID=umu-battlenet")));
  QVERIFY(omarchy.arguments.contains(QStringLiteral("STORE=battlenet")));
  QVERIFY(omarchy.arguments.contains(QStringLiteral("PROTONPATH=GE-Proton")));
  QVERIFY(omarchy.arguments.contains(QStringLiteral("PROTON_VERB=run")));
  QVERIFY(!GameLauncher::battleNetCommand(QStringLiteral("bad;id"), prefix, QStringLiteral("wine"),
                                          false)
               .isValid());
  QVERIFY(!GameLauncher::battleNetCommand(QStringLiteral("wow"), QStringLiteral("relative"),
                                          QStringLiteral("wine"), false)
               .isValid());
  QVERIFY(!GameLauncher::battleNetCommand(QStringLiteral("../escape"), prefix,
                                          QStringLiteral("wine"), false)
               .isValid());
  QVERIFY(!GameLauncher::battleNetCommand(QStringLiteral("wow"), prefix,
                                          QStringLiteral("unknown"), false)
               .isValid());
}

void CoreTests::launcherReportsInvalidAndStaleTargets() {
  GameLauncher launcher;
  QVERIFY(!launcher.launch(QStringLiteral("Lutris"), QStringLiteral("bad")));
  QCOMPARE(launcher.lastError(), QStringLiteral("This game has an invalid Lutris ID."));
  QVERIFY(!launcher.launch(QStringLiteral("Heroic"), QStringLiteral("valid"), false,
                           QStringLiteral("unknown")));
  QCOMPARE(launcher.lastError(), QStringLiteral("This game has an invalid Heroic target."));
  QVERIFY(!launcher.launch(QStringLiteral("Steam"), QStringLiteral("440"), false, {},
                           QStringLiteral("/path/that/does/not/exist")));
  QVERIFY(launcher.lastError().startsWith(QStringLiteral("The installed files are missing.")));
  QVERIFY(!launcher.launch(QStringLiteral("Battle.net"), QStringLiteral("wow;rm"), false,
                           QStringLiteral("wine"), {}, QStringLiteral("/tmp/omakade-bnet")));
  QCOMPARE(launcher.lastError(), QStringLiteral("This game has an invalid Battle.net target."));

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString prefix = directory.path() + QStringLiteral("/prefix");
  createBattleNetFixture(prefix);
  const QByteArray previousPath = qgetenv("PATH");
  const bool pathWasSet = qEnvironmentVariableIsSet("PATH");
  const auto restorePath = qScopeGuard([previousPath, pathWasSet] {
    if (pathWasSet) {
      qputenv("PATH", previousPath);
    } else {
      qunsetenv("PATH");
    }
  });
  qputenv("PATH", directory.path().toUtf8());
  QVERIFY(!launcher.launch(QStringLiteral("Battle.net"), QStringLiteral("wow"), false,
                           QStringLiteral("bottles"), {}, prefix));
  QCOMPARE(launcher.lastError(), QStringLiteral("Bottles is not installed."));
  QVERIFY(!launcher.launch(QStringLiteral("Battle.net"), QStringLiteral("wow"), false,
                           QStringLiteral("proton"), {}, prefix));
  QCOMPARE(launcher.lastError(),
           QStringLiteral("umu-launcher is not installed. Install it to launch Battle.net games "
                          "from Proton."));
}

void CoreTests::igdbApiBuildsSafeQueriesAndParsesInsights() {
  const QByteArray mappingQuery = IgdbApi::steamMappingQuery(QStringLiteral("1245620"));
  QVERIFY(mappingQuery.contains("uid = \"1245620\""));
  QVERIFY(mappingQuery.contains("external_game_source.name = \"Steam\""));
  QVERIFY(IgdbApi::steamMappingQuery(QStringLiteral("1; limit 500")).isEmpty());
  QVERIFY(IgdbApi::gameQuery(0).isEmpty());
  QVERIFY(IgdbApi::timeToBeatQuery(-1).isEmpty());

  qint64 gameId = 0;
  QString error;
  QVERIFY(IgdbApi::parseSteamMapping(R"([{"id":9,"game":1942}])", &gameId, &error));
  QCOMPARE(gameId, 1942);

  IgdbGameInsight insight;
  QVERIFY(IgdbApi::parseGame(
      R"([{"id":1942,"name":"The Witcher 3","aggregated_rating":92.6,"aggregated_rating_count":47}])",
      &insight, &error));
  QCOMPARE(insight.gameId, 1942);
  QCOMPARE(insight.title, QStringLiteral("The Witcher 3"));
  QCOMPARE(insight.criticScore, 93);
  QCOMPARE(insight.criticReviewCount, 47);

  QVERIFY(IgdbApi::parseTimeToBeat(
      R"([{"game_id":1942,"hastily":184200,"normally":370800,"completely":624600,"count":382}])",
      &insight, &error));
  QCOMPARE(insight.rushedSeconds, 184200);
  QCOMPARE(insight.normalSeconds, 370800);
  QCOMPARE(insight.completeSeconds, 624600);
  QCOMPARE(insight.timeSampleCount, 382);
  QVERIFY(!IgdbApi::parseTimeToBeat(R"([{"game_id":7,"normally":20}])", &insight, &error));
  QVERIFY(!IgdbApi::parseGame("not json", &insight, &error));
}

void CoreTests::igdbRefreshIgnoresBackgroundCatalogWork() {
  QTemporaryDir directory;
  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  GameInsightsService insights(directory.path() + QStringLiteral("/insights.db"), &settings);
  insights.m_hasClientSecret = true;
  settings.setIgdbClientId(QStringLiteral("fixtureclient"));
  QVERIFY(insights.configured());
  insights.m_appId = QStringLiteral("10");
  insights.m_refreshAppId = QStringLiteral("10"); // Previous completed foreground request.
  insights.m_statusText = QStringLiteral("Cached IGDB data");
  for (int pass = 0; pass < 3; ++pass) {
    insights.m_catalogQuery = QByteArrayLiteral("fields name; limit 1;");
    insights.m_busy = true;
    QVERIFY(insights.busy());
    QVERIFY(!insights.refreshing());
    insights.fail(QStringLiteral("Background catalog unavailable"));
    QVERIFY(!insights.refreshing());
    QCOMPARE(insights.statusText(), QStringLiteral("Cached IGDB data"));
  }
  insights.m_catalogQuery = QByteArrayLiteral("fields id; limit 1;");
  insights.m_busy = true;
  insights.m_testingConnection = true;
  insights.fail(QStringLiteral("Connection test failed"));
  QCOMPARE(insights.statusText(), QStringLiteral("Connection test failed"));
  QVERIFY(!insights.m_testingConnection);
  insights.m_catalogQuery = QByteArrayLiteral("fields name; limit 1;");
  insights.m_busy = true;
  insights.refreshSteam(QStringLiteral("10"));
  QVERIFY(insights.refreshing());
  QCOMPARE(insights.m_pendingRefreshAppId, QStringLiteral("10"));
  insights.refreshSteam(QStringLiteral("10"));
  QCOMPARE(insights.m_pendingRefreshAppId, QStringLiteral("10"));
  insights.fail(QStringLiteral("Background catalog unavailable"));
  QVERIFY(insights.refreshing()); // Queued click stays pending across the completion signal.
  QVERIFY(!insights.requestCatalog(QByteArrayLiteral("fields name; limit 1;")));
  insights.m_hasClientSecret = false; // Losing credentials cancels without sending a request.
  QTRY_VERIFY(insights.m_pendingRefreshAppId.isEmpty());
  QVERIFY(!insights.refreshing());
  insights.m_busy = true;
  insights.m_refreshAppId = QStringLiteral("10");
  QVERIFY(insights.refreshing());
  insights.m_appId = QStringLiteral("20");
  QVERIFY(!insights.refreshing()); // An old game's request cannot animate the new game's button.
  insights.m_pendingRefreshAppId = QStringLiteral("20");
  insights.loadSteam(QString{});
  QVERIFY(insights.m_pendingRefreshAppId.isEmpty());
  QVERIFY(!insights.refreshing());
  insights.m_busy = false;
}

void CoreTests::igdbInsightsLoadFromOfflineCache() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString databasePath = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("igdb-cache-fixture");
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE game_insights (source TEXT NOT NULL, app_id TEXT NOT NULL, provider TEXT "
        "NOT NULL, provider_game_id INTEGER NOT NULL, title TEXT NOT NULL, critic_score INTEGER "
        "NOT NULL, critic_review_count INTEGER NOT NULL, rushed_seconds INTEGER NOT NULL, "
        "normal_seconds INTEGER NOT NULL, complete_seconds INTEGER NOT NULL, time_sample_count "
        "INTEGER NOT NULL, updated_at INTEGER NOT NULL, PRIMARY KEY(source, app_id, provider))")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO game_insights VALUES('Steam', '10', 'igdb', 1942, 'Cached Game', 88, 31, "
        "7200, 14400, 28800, 99, 1700000000)")));
    // A remembered miss: IGDB had no entry, so provider_game_id is 0.
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO game_insights VALUES('Steam', '20', 'igdb', 0, '', -1, 0, 0, 0, 0, 0, "
        "1700000000)")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  GameInsightsService insights(databasePath, &settings);
  QTRY_VERIFY_WITH_TIMEOUT(!insights.busy(), 2000);
  insights.loadSteam(QStringLiteral("10"));
  QVERIFY(insights.available());
  QCOMPARE(insights.criticScore(), 88);
  QCOMPARE(insights.criticReviewCount(), 31);
  QCOMPARE(insights.rushedHours(), 2);
  QCOMPARE(insights.normalHours(), 4);
  QCOMPARE(insights.completeHours(), 8);
  QCOMPARE(insights.timeSampleCount(), 99);
  QCOMPARE(insights.statusText(), QStringLiteral("Cached IGDB data"));
  insights.loadSteam(QStringLiteral("20"));
  QVERIFY(!insights.available());
  QCOMPARE(insights.statusText(), QStringLiteral("IGDB has no entry for this game"));

  // Games outside Steam are cached under the IGDB match the library made for them.
  insights.m_refreshAppId = QStringLiteral("igdb:361833");
  insights.m_insight = {.gameId = 361833, .title = QStringLiteral("Valor Mortis"), .criticScore = 82,
                        .criticReviewCount = 7, .rushedSeconds = 0, .normalSeconds = 72000,
                        .completeSeconds = 0, .timeSampleCount = 4};
  insights.m_updatedAt = QDateTime::currentSecsSinceEpoch();
  QVERIFY(insights.persist());
  insights.loadSteam(QStringLiteral("igdb:361833"));
  QVERIFY(insights.available());
  QCOMPARE(insights.criticScore(), 82);
  QCOMPARE(insights.normalHours(), 20);
  // The Steam game with the same number is a different game.
  insights.loadSteam(QStringLiteral("361833"));
  QVERIFY(!insights.available());
  for (const QString& invalid : {QStringLiteral("igdb:"), QStringLiteral("igdb:0"),
                                 QStringLiteral("igdb:abc")}) {
    insights.loadSteam(invalid);
    QVERIFY(!insights.available());
    QVERIFY(insights.statusText().isEmpty());
  }
}

void CoreTests::retroAchievementsHasherAppliesHeaderStripRules() {
  QCOMPARE(RetroAchievementsHasher::consoleFor(QStringLiteral("Nintendo - Game Boy")).rule,
           RetroAchievementsHashRule::WholeFileMd5);
  QCOMPARE(RetroAchievementsHasher::consoleFor(
               QStringLiteral("Nintendo - Nintendo Entertainment System"))
               .rule,
           RetroAchievementsHashRule::NesHeaderStrip);
  QCOMPARE(RetroAchievementsHasher::consoleFor(
               QStringLiteral("Nintendo - Super Nintendo Entertainment System"))
               .rule,
           RetroAchievementsHashRule::SnesHeaderStrip);
  QCOMPARE(RetroAchievementsHasher::consoleFor(QStringLiteral("Sega - Mega Drive - Genesis")).rule,
           RetroAchievementsHashRule::WholeFileMd5);
  QCOMPARE(RetroAchievementsHasher::consoleFor(QStringLiteral("Atari - 7800")).rule,
           RetroAchievementsHashRule::Atari7800HeaderStrip);
  QCOMPARE(RetroAchievementsHasher::consoleFor(QStringLiteral("Atari - Lynx")).rule,
           RetroAchievementsHashRule::AtariLynxHeaderStrip);
  QCOMPARE(RetroAchievementsHasher::consoleFor(QStringLiteral("Sony - PlayStation")).rule,
           RetroAchievementsHashRule::Unsupported);

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QByteArray payload = "PAYLOAD-BYTES";
  const QByteArray payloadMd5 = QCryptographicHash::hash(payload, QCryptographicHash::Md5).toHex();

  const QString nesHeadered = directory.path() + QStringLiteral("/game.nes");
  {
    QFile file(nesHeadered);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray("NES\x1A", 4) + QByteArray(12, '\0') + payload);
  }
  QCOMPARE(RetroAchievementsHasher::hashFile(nesHeadered, RetroAchievementsHashRule::NesHeaderStrip)
               .value_or(QByteArray()),
           payloadMd5);

  const QString nesHeaderless = directory.path() + QStringLiteral("/plain.nes");
  {
    QFile file(nesHeaderless);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(payload);
  }
  QCOMPARE(RetroAchievementsHasher::hashFile(nesHeaderless, RetroAchievementsHashRule::NesHeaderStrip)
               .value_or(QByteArray()),
           payloadMd5);

  // SNES headers are detected at 8KB (0x2000) granularity, not 32KB — use a payload size that's
  // a multiple of 8KB but not of 32KB so the test actually distinguishes the two.
  const QString snesHeadered = directory.path() + QStringLiteral("/game.sfc");
  const QByteArray snesPayload(0x2000, 'A');
  const QByteArray snesPayloadMd5 =
      QCryptographicHash::hash(snesPayload, QCryptographicHash::Md5).toHex();
  {
    QFile file(snesHeadered);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(512, 'H') + snesPayload);
  }
  QCOMPARE(
      RetroAchievementsHasher::hashFile(snesHeadered, RetroAchievementsHashRule::SnesHeaderStrip)
          .value_or(QByteArray()),
      snesPayloadMd5);

  // PC Engine uses the same header-strip rule as SNES but at 128KB (0x20000) granularity.
  const QString pcEngineHeadered = directory.path() + QStringLiteral("/game.pce");
  const QByteArray pcEnginePayload(0x20000, 'B');
  const QByteArray pcEnginePayloadMd5 =
      QCryptographicHash::hash(pcEnginePayload, QCryptographicHash::Md5).toHex();
  {
    QFile file(pcEngineHeadered);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(512, 'H') + pcEnginePayload);
  }
  QCOMPARE(RetroAchievementsHasher::hashFile(pcEngineHeadered,
                                             RetroAchievementsHashRule::PcEngineHeaderStrip)
               .value_or(QByteArray()),
           pcEnginePayloadMd5);
  // A payload that isn't 512 bytes past a 128KB boundary must not be stripped.
  QCOMPARE(RetroAchievementsHasher::hashFile(nesHeadered, RetroAchievementsHashRule::PcEngineHeaderStrip)
               .value_or(QByteArray()),
           QCryptographicHash::hash(QByteArray("NES\x1A", 4) + QByteArray(12, '\0') + payload,
                                    QCryptographicHash::Md5)
               .toHex());

  const QString atari7800Headered = directory.path() + QStringLiteral("/game.a78");
  {
    QFile file(atari7800Headered);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(1, '\x01') + QByteArray("ATARI7800", 9) + QByteArray(118, '\0') +
              payload);
  }
  QCOMPARE(RetroAchievementsHasher::hashFile(atari7800Headered,
                                             RetroAchievementsHashRule::Atari7800HeaderStrip)
               .value_or(QByteArray()),
           payloadMd5);

  const QString lynxHeadered = directory.path() + QStringLiteral("/game.lnx");
  {
    QFile file(lynxHeadered);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray("LYNX", 4) + QByteArray(1, '\0') + QByteArray(59, '\0') + payload);
  }
  QCOMPARE(
      RetroAchievementsHasher::hashFile(lynxHeadered, RetroAchievementsHashRule::AtariLynxHeaderStrip)
          .value_or(QByteArray()),
      payloadMd5);

  QVERIFY(!RetroAchievementsHasher::hashFile(nesHeadered, RetroAchievementsHashRule::Unsupported)
               .has_value());
  QVERIFY(!RetroAchievementsHasher::hashFile(directory.path() + QStringLiteral("/missing.nes"),
                                             RetroAchievementsHashRule::WholeFileMd5)
               .has_value());
}

void CoreTests::retroAchievementsHasherReadsZipArchivedRoms() {
  // RetroArch stores archived content as "archive.zip#inner/path.rom" (see
  // RetroArchScanner::runtimeFileName), which is how the overwhelming majority of real RetroArch
  // libraries store ROMs. The hasher must read the specific zip entry, not the literal path.
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QByteArray payload = "ZIPPED-ROM-BYTES";
  const QByteArray payloadMd5 = QCryptographicHash::hash(payload, QCryptographicHash::Md5).toHex();
  const QString archivePath = directory.path() + QStringLiteral("/game.zip");
  const QString innerName = QStringLiteral("game.gb");

  int errorCode = 0;
  zip_t* archive = zip_open(archivePath.toUtf8().constData(), ZIP_CREATE | ZIP_TRUNCATE, &errorCode);
  QVERIFY(archive != nullptr);
  zip_source_t* source = zip_source_buffer(archive, payload.constData(), payload.size(), 0);
  QVERIFY(source != nullptr);
  QVERIFY(zip_file_add(archive, innerName.toUtf8().constData(), source, ZIP_FL_OVERWRITE) >= 0);
  QCOMPARE(zip_close(archive), 0);

  const QString contentPath = archivePath + QLatin1Char('#') + innerName;
  QCOMPARE(RetroAchievementsHasher::hashFile(contentPath, RetroAchievementsHashRule::WholeFileMd5)
               .value_or(QByteArray()),
           payloadMd5);

  QVERIFY(!RetroAchievementsHasher::hashFile(archivePath + QStringLiteral("#missing-entry.gb"),
                                             RetroAchievementsHashRule::WholeFileMd5)
               .has_value());
  QVERIFY(!RetroAchievementsHasher::hashFile(directory.path() +
                                                 QStringLiteral("/missing.zip#game.gb"),
                                             RetroAchievementsHashRule::WholeFileMd5)
               .has_value());
}

void CoreTests::retroAchievementsApiBuildsUrlsAndParsesResponses() {
  const QUrl gameInfoUrl =
      RetroAchievementsApi::gameInfoAndProgressUrl(QStringLiteral("KEY123"), 1942,
                                                   QStringLiteral("someuser"));
  QCOMPARE(gameInfoUrl.host(), QStringLiteral("retroachievements.org"));
  QVERIFY(gameInfoUrl.query().contains(QStringLiteral("g=1942")));
  QVERIFY(gameInfoUrl.query().contains(QStringLiteral("u=someuser")));
  QVERIFY(gameInfoUrl.query().contains(QStringLiteral("y=KEY123")));

  QCOMPARE(RetroAchievementsApi::classifyHttpResponse(0, true), RetroAchievementsApiState::Offline);
  QCOMPARE(RetroAchievementsApi::classifyHttpResponse(403, false),
           RetroAchievementsApiState::InvalidKey);
  QCOMPARE(RetroAchievementsApi::classifyHttpResponse(429, false),
           RetroAchievementsApiState::RateLimited);
  QCOMPARE(RetroAchievementsApi::classifyHttpResponse(200, false), RetroAchievementsApiState::Ready);

  QVector<RetroAchievementsConsoleRecord> consoles;
  QVERIFY(RetroAchievementsApi::parseConsoleIds(
      R"([{"ID":7,"Name":"NES/Famicom"},{"ID":1,"Name":"Genesis/Mega Drive"}])", &consoles));
  QCOMPARE(consoles.size(), 2);
  QCOMPARE(consoles.at(0).id, 7);
  QCOMPARE(consoles.at(0).name, QStringLiteral("NES/Famicom"));

  // Regression: "Game Boy" is a substring of "Game Boy Color", so naive substring matching must
  // not let the shorter, unrelated system win just because it's listed first.
  const QVector<RetroAchievementsConsoleRecord> gameBoyFamily = {
      {.id = 4, .name = QStringLiteral("Game Boy")},
      {.id = 5, .name = QStringLiteral("Game Boy Advance")},
      {.id = 6, .name = QStringLiteral("Game Boy Color")},
  };
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(gameBoyFamily, QStringLiteral("Game Boy Color")),
           6);
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(gameBoyFamily, QStringLiteral("Game Boy")), 4);
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(gameBoyFamily, QStringLiteral("PlayStation")), 0);
  const QVector<RetroAchievementsConsoleRecord> headlineSystems = {
      {.id = 7, .name = QStringLiteral("NES/Famicom")},
      {.id = 3, .name = QStringLiteral("SNES/Super Famicom")},
      {.id = 1, .name = QStringLiteral("Mega Drive")},
      {.id = 8, .name = QStringLiteral("Famicom Disk System")},
  };
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(
               headlineSystems, QStringLiteral("Nintendo Entertainment System")),
           7);
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(
               headlineSystems, QStringLiteral("Super Nintendo Entertainment System")),
           3);
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(headlineSystems,
                                                   QStringLiteral("Genesis/Mega Drive")),
           1);
  QCOMPARE(RetroAchievementsApi::bestConsoleMatch(
               headlineSystems, QStringLiteral("Nintendo - Famicom Disk System")),
           8);

  QVector<RetroAchievementsHashRecord> games;
  QVERIFY(RetroAchievementsApi::parseGameList(
      R"([{"ID":1942,"Title":"Some Game","Hashes":["ABCDEF","abc123"]}])", &games));
  QCOMPARE(games.size(), 1);
  QCOMPARE(games.at(0).gameId, qint64(1942));
  QCOMPARE(games.at(0).md5Hashes.size(), 2);
  QCOMPARE(games.at(0).md5Hashes.at(0), QStringLiteral("abcdef"));

  const QByteArray progressJson =
      R"({"ID":1942,"Title":"Some Game","Achievements":{)"
      R"("111":{"ID":111,"Title":"First","Description":"Do the thing","BadgeName":"012345",)"
      R"("DateEarned":"2021-01-02 03:04:05"},)"
      R"("112":{"ID":112,"Title":"Second","Description":"","BadgeName":"012346"}}})";
  RetroAchievementsProgressResult progress;
  QString error;
  QCOMPARE(RetroAchievementsApi::parseGameInfoAndProgress(progressJson, &progress, &error),
           RetroAchievementsApiState::Ready);
  QVERIFY(error.isEmpty());
  QCOMPARE(progress.total, 2);
  QCOMPARE(progress.unlocked, 1);
  bool foundUnlocked = false;
  bool foundLocked = false;
  for (const RetroAchievementsAchievementRecord& achievement : progress.achievements) {
    if (achievement.apiName == QStringLiteral("111")) {
      QVERIFY(achievement.unlocked);
      QCOMPARE(achievement.unlockTime, qint64(1609556645));
      QVERIFY(achievement.iconUrl.endsWith(QStringLiteral("012345.png")));
      foundUnlocked = true;
    } else if (achievement.apiName == QStringLiteral("112")) {
      QVERIFY(!achievement.unlocked);
      QVERIFY(achievement.iconUrl.endsWith(QStringLiteral("012346_lock.png")));
      foundLocked = true;
    }
  }
  QVERIFY(foundUnlocked);
  QVERIFY(foundLocked);

  RetroAchievementsProgressResult errorResult;
  QCOMPARE(RetroAchievementsApi::parseGameInfoAndProgress(R"({"Error":"Game not found"})",
                                                          &errorResult, &error),
           RetroAchievementsApiState::RemoteError);
  QCOMPARE(error, QStringLiteral("Game not found"));
  QCOMPARE(RetroAchievementsApi::parseGameInfoAndProgress("not json", &errorResult, &error),
           RetroAchievementsApiState::RemoteError);
}

void CoreTests::retroArchModelReadsCachedRetroAchievementsSummary() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString databasePath = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("retroachievements-cache-fixture");
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE retroarch_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
        "content_path TEXT NOT NULL, core_path TEXT, core_name TEXT, cover_path TEXT, hero_path "
        "TEXT, system TEXT NOT NULL DEFAULT '', playtime_seconds INTEGER NOT NULL DEFAULT 0, "
        "last_played INTEGER NOT NULL DEFAULT 0, flatpak INTEGER NOT NULL DEFAULT 0, favorite "
        "INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT "
        "NULL)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO retroarch_games(game_id, name, content_path, system, observed_at) VALUES("
        "'rg-1', 'Test Game', '/tmp/test.gb', 'Nintendo - Game Boy', 1700000000)")));
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE achievement_summary (app_id TEXT PRIMARY KEY, unlocked INTEGER NOT NULL, "
        "total INTEGER NOT NULL, source TEXT NOT NULL, updated_at INTEGER NOT NULL)")));
    QVERIFY(query.exec(QStringLiteral("INSERT INTO achievement_summary VALUES('rg-1', 3, 10, "
                                      "'retroachievements', 1700000000)")));
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE achievements (app_id TEXT NOT NULL, api_name TEXT NOT NULL, title TEXT "
        "NOT NULL, description TEXT, icon_url TEXT, icon_path TEXT, unlocked INTEGER NOT NULL, "
        "unlock_time INTEGER NOT NULL, rarity REAL NOT NULL, hidden INTEGER NOT NULL, "
        "current_progress REAL NOT NULL, maximum_progress REAL NOT NULL, source TEXT NOT NULL, "
        "PRIMARY KEY(app_id, api_name))")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  RetroArchGameModel model(databasePath);
  QCOMPARE(model.rowCount(), 1);
  const QModelIndex row = model.index(0);
  QCOMPARE(model.data(row, GameRoles::AchievementsUnlocked).toInt(), 3);
  QCOMPARE(model.data(row, GameRoles::AchievementsTotal).toInt(), 10);
  QCOMPARE(model.data(row, GameRoles::Progress).toInt(), 30);

  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "UPDATE achievement_summary SET unlocked = 10, total = 10 WHERE app_id = 'rg-1'")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  QSignalSpy dataChangedSpy(&model, &RetroArchGameModel::dataChanged);
  model.reloadAchievementSummary(QStringLiteral("rg-1"));
  QCOMPARE(dataChangedSpy.count(), 1);
  QCOMPARE(model.data(row, GameRoles::AchievementsUnlocked).toInt(), 10);
  QCOMPARE(model.data(row, GameRoles::Progress).toInt(), 100);

  model.clearAchievementSummaries();
  QCOMPARE(dataChangedSpy.count(), 2);
  QCOMPARE(model.data(row, GameRoles::AchievementsUnlocked).toInt(), 0);
  QCOMPARE(model.data(row, GameRoles::AchievementsTotal).toInt(), 0);

  model.reloadAchievementSummary(QStringLiteral("rg-1"));
  QCOMPARE(model.data(row, GameRoles::AchievementsUnlocked).toInt(), 10);
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("DELETE FROM achievement_summary WHERE app_id = 'rg-1'")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
  model.reloadAchievementSummary(QStringLiteral("rg-1"));
  QCOMPARE(model.data(row, GameRoles::AchievementsUnlocked).toInt(), 0);
  QCOMPARE(model.data(row, GameRoles::AchievementsTotal).toInt(), 0);
}

void CoreTests::retroAchievementsServiceClearsCacheOnAccountSwitch() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString databasePath = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("retroachievements-account-switch-fixture");
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE achievement_summary (app_id TEXT PRIMARY KEY, unlocked INTEGER NOT NULL, "
        "total INTEGER NOT NULL, source TEXT NOT NULL, updated_at INTEGER NOT NULL)")));
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE achievements (app_id TEXT NOT NULL, api_name TEXT NOT NULL, title TEXT "
        "NOT NULL, description TEXT, icon_url TEXT, icon_path TEXT, unlocked INTEGER NOT NULL, "
        "unlock_time INTEGER NOT NULL, rarity REAL NOT NULL, hidden INTEGER NOT NULL, "
        "current_progress REAL NOT NULL, maximum_progress REAL NOT NULL, source TEXT NOT NULL, "
        "PRIMARY KEY(app_id, api_name))")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  RetroAchievementsService service(databasePath, &settings);
  QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 2000);

  service.setUsername(QStringLiteral("accountA"));
  QCOMPARE(service.username(), QStringLiteral("accountA"));

  // Seed progress as if account A had already refreshed this game.
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("INSERT INTO achievement_summary VALUES('rg-1', 3, 10, "
                                      "'retroachievements', 1700000000)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO achievements VALUES('rg-1', 'ach-1', 'Title', '', '', '', 1, 1700000000, 0, "
        "0, 1, 1, 'retroachievements')")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  // Switching to a different account must not leave account A's cached progress behind for
  // account B to silently reuse.
  QSignalSpy achievementsClearedSpy(&service, &RetroAchievementsService::achievementsCleared);
  service.setUsername(QStringLiteral("accountB"));
  QCOMPARE(achievementsClearedSpy.count(), 1);

  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(databasePath);
    QVERIFY(database.open());
    QSqlQuery verify(database);
    QVERIFY(verify.exec(QStringLiteral(
        "SELECT COUNT(*) FROM achievement_summary WHERE source = 'retroachievements'")));
    QVERIFY(verify.next());
    QCOMPARE(verify.value(0).toInt(), 0);
    QVERIFY(verify.exec(
        QStringLiteral("SELECT COUNT(*) FROM achievements WHERE source = 'retroachievements'")));
    QVERIFY(verify.next());
    QCOMPARE(verify.value(0).toInt(), 0);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::retroAchievementsServiceBlocksAccountSwitchWhileBusy() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  settings.setRetroAchievementsUsername(QStringLiteral("accountA"));
  RetroAchievementsService service(directory.path() + QStringLiteral("/library.sqlite3"),
                                   &settings);
  QVERIFY(service.busy());

  service.setUsername(QStringLiteral("accountB"));
  QCOMPARE(service.username(), QStringLiteral("accountA"));
  QVERIFY(service.statusText().contains(QStringLiteral("still busy")));
  QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 2000);
}

void CoreTests::stressLibraryContainsOneThousandGames() {
  MockGameModel games(nullptr, 1000);
  QCOMPARE(games.rowCount(), 1000);
  QCOMPARE(games.get(999).value(QStringLiteral("title")).toString(),
           QStringLiteral("Wild Orbit 40"));
}

void CoreTests::nativePortCatalogMatchesConsoleGames() {
  // This also verifies the resource is linked into consumers of the static core library.
  const PortCatalog& catalog = PortCatalog::bundled();
  QVERIFY(!catalog.ports().isEmpty());
  QVERIFY(catalog.find(QStringLiteral("goldeneye-pc-port")) != nullptr);
  const auto serial = catalog.portsFor(QStringLiteral("ps4"), QStringLiteral("cusa-01623"), {});
  QVERIFY(!serial.isEmpty());
  QCOMPARE(serial.first()->id, QStringLiteral("spartanport"));
  QVERIFY(catalog.portsFor(QStringLiteral("ps3"), QStringLiteral("CUSA01623"), {}).isEmpty());
  QCOMPARE(PortCatalog::normalizedTitle(
               QStringLiteral("Legend of Zelda, The - Ocarina of Time (USA) [!]")),
           PortCatalog::normalizedTitle(QStringLiteral("The Legend of Zelda: Ocarina of Time")));
  QCOMPARE(PortCatalog::normalizedTitle(QStringLiteral("Ratchet & Clank")),
           PortCatalog::normalizedTitle(QStringLiteral("Ratchet and Clank")));
  QVERIFY(PortCatalog::fileMatches(QStringLiteral("GE007-linux-x86_64.AppImage"),
                                   QStringLiteral("ge007")));
  QVERIFY(!PortCatalog::fileMatches(QStringLiteral("notge007backup"), QStringLiteral("ge007")));
  QString error;
  QVERIFY(PortCatalog::fromJson("{broken", &error).ports().isEmpty());
  QVERIFY(!error.isEmpty());
  QVERIFY(PortCatalog::fromJson(R"({"schema":999,"ports":[]})", &error).ports().isEmpty());
  QVERIFY(!error.isEmpty());
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString settingsPath = directory.path() + QStringLiteral("/config.toml");
  {
    AppSettings settings(settingsPath);
    QVERIFY(settings.kytyAutoEnabled());
    QVERIFY(settings.nativePortsAutoEnabled());
    settings.setKytyEnabled(true);
    settings.setNativePortsEnabled(true);
  }
  {
    AppSettings settings(settingsPath);
    QVERIFY(settings.kytyEnabled());
    QVERIFY(settings.nativePortsEnabled());
    QVERIFY(!settings.kytyAutoEnabled());
    QVERIFY(!settings.nativePortsAutoEnabled());
    settings.setKytyEnabled(false);
    settings.setNativePortsEnabled(false);
  }
  AppSettings disabled(settingsPath);
  QVERIFY(!disabled.kytyEnabled());
  QVERIFY(!disabled.nativePortsEnabled());
  QVERIFY(!disabled.kytyAutoEnabled());
  QVERIFY(!disabled.nativePortsAutoEnabled());
}

void CoreTests::desktopLaunchersRespectPrecedenceWithoutExecuting() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString user = directory.path() + QStringLiteral("/user");
  const QString system = directory.path() + QStringLiteral("/system");
  const QString marker = directory.path() + QStringLiteral("/should-not-exist");
  const QString executable = directory.path() + QStringLiteral("/wrapper");
  writeFile(executable,
            QStringLiteral("#!/bin/sh\ntouch '%1'\nexec ./ge007\n").arg(marker).toUtf8());
  QVERIFY(
      QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const auto entry = [&executable](const QString& title, const QString& extras = {}) {
    return QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nExec=\"%2\" \"two words\" "
                          "%% %c %k %i %U\nIcon=game-icon\n%3")
        .arg(title, executable, extras)
        .toUtf8();
  };
  writeFile(user + QStringLiteral("/hidden.desktop"),
            entry(QStringLiteral("Hidden"), QStringLiteral("Hidden=true\n")));
  writeFile(system + QStringLiteral("/hidden.desktop"), entry(QStringLiteral("Must stay hidden")));
  writeFile(user + QStringLiteral("/game.desktop"), entry(QStringLiteral("User game")));
  writeFile(system + QStringLiteral("/game.desktop"), entry(QStringLiteral("System game")));
  writeFile(user + QStringLiteral("/nodisplay.desktop"),
            entry(QStringLiteral("Settings"), QStringLiteral("NoDisplay=true\n")));
  writeFile(user + QStringLiteral("/terminal.desktop"),
            entry(QStringLiteral("Terminal"), QStringLiteral("Terminal=true\n")));
  const auto launchers = DesktopLaunchers::scan({user, system});
  QCOMPARE(launchers.size(), 1);
  const DesktopLauncher& launcher = launchers.first();
  QCOMPARE(launcher.entry.title, QStringLiteral("User game"));
  QCOMPARE(launcher.entry.arguments,
           QStringList({QStringLiteral("two words"), QStringLiteral("%"),
                        QStringLiteral("User game"), user + QStringLiteral("/game.desktop"),
                        QStringLiteral("--icon"), QStringLiteral("game-icon")}));
  QVERIFY(launcher.localPrograms.contains(QStringLiteral("ge007")));
  QVERIFY(!QFileInfo::exists(marker));
  const QString bad = user + QStringLiteral("/bad.desktop");
  writeFile(bad, entry(QStringLiteral("Invalid")).replace("%U", "%Z"));
  QVERIFY(!DesktopEntry::read(bad).has_value());
  writeFile(bad, entry(QStringLiteral("Missing dependency"),
                       QStringLiteral("TryExec=omakade-nonexistent-test-binary\n")));
  QVERIFY(!DesktopEntry::read(bad).has_value());
}

void CoreTests::kytyScansConfiguredGamesAndPrefersWrappers() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/PS5 games");
  const QString game = root + QStringLiteral("/a-original");
  const QString duplicate = root + QStringLiteral("/b-copy");
  const QString emulator = directory.path() + QStringLiteral("/kyty/kyty_emulator");
  const QString wrapper = directory.path() + QStringLiteral("/run-kyty-test");
  const QString applications = directory.path() + QStringLiteral("/applications");
  const QString config = directory.path() + QStringLiteral("/Kyty.ini");
  const QByteArray param =
      R"({"titleId":"PPSA12345","localizedParameters":{"defaultLanguage":"fr-FR","fr-FR":{"titleName":"Jeu test"},"en-US":{"titleName":"Test game"}}})";
  for (const QString& folder : {game, duplicate}) {
    writeFile(folder + QStringLiteral("/eboot.bin"), "synthetic");
    writeFile(folder + QStringLiteral("/sce_sys/param.json"), param);
    writeFile(folder + QStringLiteral("/sce_sys/icon0.png"), "cover");
  }
  writeFile(emulator, "#!/bin/sh\nexit 99\n");
  writeFile(wrapper,
            QStringLiteral(
                "#!/bin/sh\n# kyty game PPSA12345\nexec \"%1\" --game \"%2\" --custom-setting\n")
                .arg(emulator, game)
                .toUtf8());
  for (const QString& executable : {emulator, wrapper})
    QVERIFY(
        QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  writeFile(config, QStringLiteral("[General]\ngame_dir=%1\n").arg(root).toUtf8());
  const KytyScanner::Options options{
      {applications}, {config}, {QFileInfo(emulator).absolutePath()}, {}};
  const KytyScanner::Options conventional{
      {applications}, {}, {QFileInfo(emulator).absolutePath()}, {root}};
  QCOMPARE(KytyScanner::scan(conventional).games.size(), 1);
  auto scan = KytyScanner::scan(options);
  QCOMPARE(scan.games.size(), 1);
  QCOMPARE(scan.games.first().gameId, QStringLiteral("PPSA12345"));
  QCOMPARE(scan.games.first().title, QStringLiteral("Jeu test"));
  QCOMPARE(scan.games.first().system, QStringLiteral("ps5"));
  QCOMPARE(scan.games.first().executable, emulator);
  QCOMPARE(scan.games.first().arguments,
           QStringList({QStringLiteral("--game"), game, QStringLiteral("--fullscreen")}));
  QCOMPARE(scan.games.first().coverPath, game + QStringLiteral("/sce_sys/icon0.png"));
  const QString desktop = applications + QStringLiteral("/game.desktop");
  writeFile(desktop, QStringLiteral("[Desktop Entry]\nType=Application\nName=Jeu test\nExec=\"%1\" "
                                    "\"literal argument\"\nPath=%2\nCategories=Game;\n")
                         .arg(wrapper, directory.path())
                         .toUtf8());
  scan = KytyScanner::scan(options);
  QCOMPARE(scan.games.size(), 1);
  QCOMPARE(scan.games.first().executable, wrapper);
  QCOMPARE(scan.games.first().arguments, QStringList{QStringLiteral("literal argument")});
  QCOMPARE(scan.games.first().directory, directory.path());
  QCOMPARE(scan.games.first().desktopEntry, desktop);
  QVERIFY(QDir().rename(root, root + QStringLiteral("-offline")));
  scan = KytyScanner::scan(options);
  QVERIFY(scan.incomplete);
  QVERIFY(!scan.warnings.isEmpty());
  QVERIFY(QDir().rename(root + QStringLiteral("-offline"), root));
  // One bad dump must not prevent fresh valid games from reaching the library.
  writeFile(duplicate + QStringLiteral("/sce_sys/param.json"), "{malformed");
  scan = KytyScanner::scan(options);
  QCOMPARE(scan.games.size(), 1);
  QVERIFY(!scan.incomplete);
  QVERIFY(!scan.warnings.isEmpty());
  LauncherGameModel model({QStringLiteral("Kyty"), QStringLiteral("kyty"), {}, {}},
                          directory.filePath(QStringLiteral("library.sqlite3")));
  model.applyScan(scan);
  QCOMPARE(model.gameIds(), QStringList{QStringLiteral("PPSA12345")});
  writeFile(game + QStringLiteral("/sce_sys/param.json"), "{malformed");
  scan = KytyScanner::scan(options);
  QVERIFY(scan.games.isEmpty());
  QVERIFY(!scan.incomplete);
  QVERIFY(!scan.warnings.isEmpty());
}

void CoreTests::nativePortsFindWrappersAndAppImages() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString apps = directory.path() + QStringLiteral("/applications");
  const QString images = directory.path() + QStringLiteral("/images");
  const QString wrapper = directory.path() + QStringLiteral("/play-goldeneye");
  writeFile(wrapper, "#!/bin/sh\nexec ./ge007 \"two words\"\n");
  QVERIFY(QFile::setPermissions(wrapper, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const QString desktop = apps + QStringLiteral("/goldeneye.desktop");
  writeFile(desktop, QStringLiteral("[Desktop Entry]\nType=Application\nName=GoldenEye "
                                    "007\nExec=\"%1\"\nPath=%2\nCategories=Game;\n")
                         .arg(wrapper, directory.path())
                         .toUtf8());
  const QString goldeneye = images + QStringLiteral("/GE007-linux.AppImage");
  const QString zelda = images + QStringLiteral("/Zelda/Zelda64Recompiled-linux.AppImage");
  const QString nonExecutable = images + QStringLiteral("/starship.AppImage");
  for (const QString& image : {goldeneye, zelda, nonExecutable})
    writeFile(image, "synthetic");
  for (const QString& image : {goldeneye, zelda})
    QVERIFY(QFile::setPermissions(image, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const auto scan = NativePortScanner::scan({{apps}, {images}}, PortCatalog::bundled());
  QCOMPARE(scan.games.size(), 2);
  const auto golden =
      std::find_if(scan.games.cbegin(), scan.games.cend(), [](const LauncherGameRecord& game) {
        return game.gameId == QLatin1String("goldeneye-pc-port");
      });
  QVERIFY(golden != scan.games.cend());
  QCOMPARE(golden->executable, wrapper);
  QCOMPARE(golden->desktopEntry, desktop);
  const auto recomp =
      std::find_if(scan.games.cbegin(), scan.games.cend(), [](const LauncherGameRecord& game) {
        return game.gameId == QLatin1String("zelda64recomp");
      });
  QVERIFY(recomp != scan.games.cend());
  QCOMPARE(recomp->executable, zelda);
  QCOMPARE(recomp->directory, QFileInfo(zelda).absolutePath());

  // A common catalog token in an ancestor folder does not identify an unrelated app.
  const QString unrelated = directory.filePath(QStringLiteral("starship/applications"));
  const QString editor = directory.filePath(QStringLiteral("starship/editor"));
  writeFile(editor, "#!/bin/sh\nexit 0\n");
  QVERIFY(QFile::setPermissions(editor, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const QString editorDesktop = unrelated + QStringLiteral("/editor.desktop");
  writeFile(editorDesktop,
            QStringLiteral("[Desktop Entry]\nType=Application\nName=Text Editor\nExec=\"%1\"\nCategories=Utility;\n")
                .arg(editor).toUtf8());
  QVERIFY(NativePortScanner::scan({{unrelated}, {}}, PortCatalog::bundled()).games.isEmpty());
  // Folder fallback remains available for game entries, including launchers whose title
  // is sufficient even without a Game category.
  writeFile(editorDesktop,
            QStringLiteral("[Desktop Entry]\nType=Application\nName=Star Fox 64\nExec=\"%1\"\nCategories=Utility;\n")
                .arg(editor).toUtf8());
  QCOMPARE(NativePortScanner::scan({{unrelated}, {}}, PortCatalog::bundled()).games.size(), 1);
  writeFile(editorDesktop,
            QStringLiteral("[Desktop Entry]\nType=Application\nName=My game\nExec=\"%1\"\nCategories=Game;\n")
                .arg(editor).toUtf8());
  QCOMPARE(NativePortScanner::scan({{unrelated}, {}}, PortCatalog::bundled()).games.size(), 1);
}

void CoreTests::wave5OmarchyAndLinuxSources() {
  QTemporaryDir root;
  QVERIFY(root.isValid());

  // 1. Minecraft & Prism Launcher (native + Flatpak + official + Java matcher).
  {
    const QString nativeInstances = root.filePath("prism-native/instances");
    const QString flatpakInstances =
        root.filePath(".var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher/instances");
    const QString instA = nativeInstances + "/Fabric121";
    const QString instB = flatpakInstances + "/ModpackB";
    QVERIFY(QDir().mkpath(instA + "/.minecraft"));
    QVERIFY(QDir().mkpath(instB));
    writeFile(instA + "/instance.cfg",
              "name=Fabric 1.21\niconKey=grass\nlastLaunchTime=1700000000000\ntotalTimePlayed=7200\n");
    writeFile(instB + "/instance.cfg", "name=Modpack B\ntotalTimePlayed=1800\n");
    const QString officialRoot = root.filePath("official-mc");
    QVERIFY(QDir().mkpath(officialRoot));
    writeFile(officialRoot + "/launcher_profiles.json",
              R"({"profiles":{"p1":{"name":"Default","lastUsed":"2026-01-01T00:00:00.000Z"}}})");

    const LauncherScanResult mc = MinecraftScanner::scan({
        .prismInstanceRoots = {nativeInstances, flatpakInstances},
        .officialRoot = officialRoot,
        .prismExecutable = QStringLiteral("/usr/bin/prismlauncher"),
        .flatpakExecutable = QStringLiteral("/usr/bin/flatpak"),
        .officialExecutable = QStringLiteral("/usr/bin/minecraft-launcher"),
    });
    QCOMPARE(mc.games.size(), 3);
    QVERIFY(!mc.incomplete);
    const auto fabric = std::find_if(mc.games.cbegin(), mc.games.cend(), [](const auto& g) {
      return g.title == QLatin1String("Fabric 1.21");
    });
    QVERIFY(fabric != mc.games.cend());
    QCOMPARE(fabric->playtimeSeconds, 7200);
    QCOMPARE(fabric->lastPlayed, 1700000000);
    QCOMPARE(fabric->arguments, (QStringList{QStringLiteral("--launch"), QStringLiteral("Fabric121")}));

    // Dedicated Java matcher: matches Prism instance by --gameDir, ignores unrelated Java apps.
    const QVector<LauncherInstalls::Record> mcRecs{
        {.source = QStringLiteral("Minecraft"),
         .sessionKey = fabric->gameId,
         .title = fabric->title,
         .installPath = fabric->path,
         .executablePath = fabric->executable,
         .extraExecutables = {},
         .launchArguments = fabric->arguments,
         .winePrefix = {}},
    };
    const QVector<ProcessSnapshot> javaProcs{
        {.pid = 501,
         .procStart = 5001,
         .comm = QStringLiteral("java"),
         .arguments = {QStringLiteral("/usr/bin/java"), QStringLiteral("-jar"),
                       QStringLiteral("/opt/ide/app.jar")},
         .exePath = QStringLiteral("/usr/bin/java")},
        {.pid = 502,
         .procStart = 5002,
         .comm = QStringLiteral("java"),
         .arguments = {QStringLiteral("/usr/bin/java"), QStringLiteral("--gameDir"),
                       fabric->path + QStringLiteral("/.minecraft")},
         .exePath = QStringLiteral("/usr/bin/java")},
    };
    const auto mcMatches = LauncherInstalls::matchProcesses(javaProcs, mcRecs);
    QCOMPARE(mcMatches.size(), 1);
    QCOMPARE(mcMatches.first().pid, 502);
    QCOMPARE(mcMatches.first().emulator, QStringLiteral("Minecraft"));
    QCOMPARE(mcMatches.first().gamePath, fabric->gameId);
  }

  // 2. NVIDIA GeForce NOW Flatpak.
  {
    const QString exportDir = root.filePath("flatpak-exports");
    QVERIFY(QDir().mkpath(exportDir + "/share/applications"));
    writeFile(exportDir + "/share/applications/com.nvidia.geforcenow.desktop",
              "[Desktop Entry]\nType=Application\nName=NVIDIA GeForce NOW\n");
    const LauncherScanResult gfn = GeForceNowScanner::scan({
        .flatpakExportDirs = {exportDir},
        .flatpakExecutable = QStringLiteral("/usr/bin/flatpak"),
    });
    QCOMPARE(gfn.games.size(), 1);
    QVERIFY(gfn.games.first().flatpak);
    QCOMPARE(gfn.games.first().arguments,
             (QStringList{QStringLiteral("run"), QStringLiteral("com.nvidia.geforcenow")}));
  }

  // 3. Xbox Cloud Gaming + WindowSession isolation against Game Vibes.
  {
    QVERIFY(XboxCloudScanner::isAllowedUrl(QStringLiteral("https://www.xbox.com/en-US/play")));
    QVERIFY(!XboxCloudScanner::isAllowedUrl(QStringLiteral("https://evil.example.com/en-US/play")));
    QVERIFY(!XboxCloudScanner::isAllowedUrl(QStringLiteral("http://www.xbox.com/en-US/play")));
    const QString appsDir = root.filePath("xbox-apps");
    QVERIFY(QDir().mkpath(appsDir));
    writeFile(appsDir + "/Xbox Cloud Gaming.desktop",
              "[Desktop Entry]\nType=Application\nName=Xbox Cloud Gaming\n"
              "Exec=omarchy-launch-webapp https://www.xbox.com/en-US/play\n");
    const LauncherScanResult xc = XboxCloudScanner::scan({
        .applicationDirectories = {appsDir},
        .webappLauncher = QStringLiteral("/usr/share/omarchy/bin/omarchy-launch-webapp"),
    });
    QCOMPARE(xc.games.size(), 1);
    QCOMPARE(xc.games.first().gameId, QStringLiteral("xbox-cloud-gaming"));
    QVERIFY(WindowSession::isWindowSessionSource(QStringLiteral("Xbox Cloud Gaming")));
    QVERIFY(WindowSession::matchesClass(QStringLiteral("chrome-www.xbox.com__en-US_play-Default"),
                                        QStringLiteral("Xbox Cloud Gaming")));
    QVERIFY(!WindowSession::matchesClass(QStringLiteral("chrome-www.xbox.com__en-US_games-Default"),
                                         QStringLiteral("Xbox Cloud Gaming")));
    QVERIFY(!WindowSession::matchesClass(QStringLiteral("chrome-127.0.0.1__game-vibes-Default"),
                                         QStringLiteral("Xbox Cloud Gaming")));
    // Simultaneous web apps (and non-game Xbox store web apps) keep separate window addresses.
    const QJsonArray clients{
        QJsonObject{{"address", "0x111"}, {"mapped", true}, {"class", "chrome-127.0.0.1__game-vibes-Default"}},
        QJsonObject{{"address", "0x155"}, {"mapped", true}, {"class", "chrome-www.xbox.com__en-US_games-Default"}},
        QJsonObject{{"address", "0x222"}, {"mapped", true}, {"class", "chrome-www.xbox.com__en-US_play-Default"}},
    };
    QCOMPARE(WindowSession::find(clients, QStringLiteral("Game Vibes")).value("address").toString(),
             QStringLiteral("0x111"));
    QCOMPARE(WindowSession::find(clients, QStringLiteral("Xbox Cloud Gaming"), {}, {QStringLiteral("0x111")})
                 .value("address")
                 .toString(),
             QStringLiteral("0x222"));
  }

  // 4. Bottles (safe YAML parser, Battle.net dedupe, anchor refusal).
  {
    const QString bottlesRoot = root.filePath("bottles");
    QVERIFY(QDir().mkpath(bottlesRoot + "/Gaming"));
    QVERIFY(QDir().mkpath(bottlesRoot + "/UnsafeAnchor"));
    writeFile(bottlesRoot + "/Gaming/bottle.yml",
              "Name: Gaming\n"
              "External_Programs:\n"
              "  prog-1:\n"
              "    id: prog-1\n"
              "    name: 'Hades II'\n"
              "    executable: Hades2.exe\n"
              "    path: /games/hades2/Hades2.exe\n"
              "    folder: /games/hades2\n"
              "  prog-bnet:\n"
              "    id: prog-bnet\n"
              "    name: Battle.net\n"
              "    executable: Battle.net.exe\n"
              "    path: /games/bnet/Battle.net.exe\n");
    writeFile(bottlesRoot + "/UnsafeAnchor/bottle.yml",
              "Name: &bomb Evil\nExternal_Programs:\n  a: *bomb\n");
    const LauncherScanResult bt = BottlesScanner::scan({
        .bottleRoots = {bottlesRoot},
        .bottlesCli = QStringLiteral("/usr/bin/bottles-cli"),
        .flatpakExecutable = QStringLiteral("/usr/bin/flatpak"),
    });
    QCOMPARE(bt.games.size(), 1);
    QCOMPARE(bt.games.first().title, QStringLiteral("Hades II"));
    QCOMPARE(bt.games.first().arguments,
             (QStringList{QStringLiteral("run"), QStringLiteral("-b"), QStringLiteral("Gaming"),
                          QStringLiteral("-p"), QStringLiteral("Hades II")}));
    QVERIFY(!bt.warnings.isEmpty());
  }

  // 5. Itch.io read-only butler.db + imported playtime.
  {
    const QString butlerDb = root.filePath("butler.db");
    const QString conn = QStringLiteral("itch-test-conn");
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
      db.setDatabaseName(butlerDb);
      QVERIFY(db.open());
      QSqlQuery q(db);
      QVERIFY(q.exec("CREATE TABLE install_locations (id TEXT PRIMARY KEY, path TEXT)"));
      QVERIFY(q.exec("CREATE TABLE games (id INTEGER PRIMARY KEY, title TEXT)"));
      QVERIFY(q.exec("CREATE TABLE caves (id TEXT PRIMARY KEY, game_id INTEGER, "
                     "install_location_id TEXT, install_folder_name TEXT, "
                     "seconds_run INTEGER, last_touched_at TEXT)"));
      QVERIFY(q.exec("INSERT INTO install_locations VALUES ('loc1', '/games/itch')"));
      QVERIFY(q.exec("INSERT INTO games VALUES (999, 'A Short Hike')"));
      QVERIFY(q.exec("INSERT INTO caves VALUES ('cave1', 999, 'loc1', 'ashorthike', 5400, "
                     "'2026-02-02T12:00:00.000Z')"));
      db.close();
    }
    QSqlDatabase::removeDatabase(conn);
    const LauncherScanResult itch = ItchScanner::scan({
        .databasePaths = {butlerDb},
        .itchExecutable = QStringLiteral("/usr/bin/itch"),
        .flatpakExecutable = QStringLiteral("/usr/bin/flatpak"),
        .xdgOpenExecutable = QStringLiteral("/usr/bin/xdg-open"),
    });
    QCOMPARE(itch.games.size(), 1);
    QCOMPARE(itch.games.first().title, QStringLiteral("A Short Hike"));
    QCOMPARE(itch.games.first().playtimeSeconds, 5400);
    QCOMPARE(itch.games.first().path, QStringLiteral("/games/itch/ashorthike"));

    // Verify LauncherGameModel persists and surfaces imported playtimeSeconds.
    const QString modelDb = root.filePath("itch-model.sqlite3");
    LauncherGameModel itchModel({QStringLiteral("Itch.io"), QStringLiteral("itch"), {}, {}}, modelDb);
    itchModel.applyScan(itch);
    QCOMPARE(itchModel.rowCount(), 1);
    QCOMPARE(itchModel.index(0).data(GameRoles::PlaytimeSeconds).toLongLong(), 5400);
  }

  // 6. ScummVM & standalone emulator catalog routes (3DS Azahar/Citra, OG Xbox xemu, mGBA, DuckStation).
  {
    const QString ini = root.filePath("scummvm.ini");
    writeFile(ini, "[scummvm]\nversioninfo=2.8.1\n\n[monkey-vga]\ndescription=The Secret of Monkey Island\npath=/games/scummvm/mi1\n");
    const LauncherScanResult sv = ScummvmScanner::scan({
        .configPaths = {ini},
        .scummvmExecutable = QStringLiteral("/usr/bin/scummvm"),
        .flatpakExecutable = QStringLiteral("/usr/bin/flatpak"),
    });
    QCOMPARE(sv.games.size(), 1);
    QCOMPARE(sv.games.first().title, QStringLiteral("The Secret of Monkey Island"));
    QCOMPARE(sv.games.first().arguments, QStringList{QStringLiteral("monkey-vga")});

    // ScummVM idle launcher must NOT match a single cached ScummVM game; target ID must match.
    const LauncherInstalls::Record scummRec{
        .source = QStringLiteral("ScummVM"),
        .sessionKey = QStringLiteral("monkey-vga"),
        .title = QStringLiteral("The Secret of Monkey Island"),
        .installPath = QStringLiteral("/games/scummvm/mi1"),
        .executablePath = QStringLiteral("/usr/bin/scummvm"),
        .extraExecutables = {},
        .launchArguments = {QStringLiteral("monkey-vga")},
        .winePrefix = {},
    };
    ProcessSnapshot idleScumm;
    idleScumm.pid = 7001;
    idleScumm.procStart = 100;
    idleScumm.comm = QStringLiteral("scummvm");
    idleScumm.exePath = QStringLiteral("/usr/bin/scummvm");
    idleScumm.arguments = {QStringLiteral("/usr/bin/scummvm")};
    QVERIFY(LauncherInstalls::matchProcesses({idleScumm}, {scummRec}).isEmpty());

    ProcessSnapshot activeScumm = idleScumm;
    activeScumm.pid = 7002;
    activeScumm.arguments = {QStringLiteral("/usr/bin/scummvm"), QStringLiteral("monkey-vga")};
    const auto scummMatches = LauncherInstalls::matchProcesses({activeScumm}, {scummRec});
    QCOMPARE(scummMatches.size(), 1);
    QCOMPARE(scummMatches.first().gamePath, QStringLiteral("monkey-vga"));

    // ScummVM disambiguates native vs Flatpak records sharing the same target ID, and
    // rejects ambiguous multiple native configs rather than picking by path length.
    const LauncherInstalls::Record flatpakScummRec{
        .source = QStringLiteral("ScummVM"),
        .sessionKey = QStringLiteral("scummvm:flatpak:abcd12345678:monkey-vga"),
        .title = QStringLiteral("Monkey Island (Flatpak)"),
        .installPath = QStringLiteral("/games/scummvm/much/longer/install/path/mi1"),
        .executablePath = QStringLiteral("/usr/bin/flatpak"),
        .extraExecutables = {},
        .launchArguments = {QStringLiteral("run"), QStringLiteral("org.scummvm.ScummVM"),
                            QStringLiteral("monkey-vga")},
        .winePrefix = {},
    };
    const auto nativeDisambiguated =
        LauncherInstalls::matchProcesses({activeScumm}, {scummRec, flatpakScummRec});
    QCOMPARE(nativeDisambiguated.size(), 1);
    QCOMPARE(nativeDisambiguated.first().gamePath, QStringLiteral("monkey-vga"));

    LauncherInstalls::Record secondNativeScumm = scummRec;
    secondNativeScumm.sessionKey = QStringLiteral("scummvm:native:ffff12345678:monkey-vga");
    secondNativeScumm.installPath = QStringLiteral("/games/scummvm/another/longer/path/mi1");
    QVERIFY(LauncherInstalls::matchProcesses({activeScumm}, {scummRec, secondNativeScumm}).isEmpty());

    // System-wide GeForce NOW Flatpak record (/var/lib/flatpak/exports) survives preparation.
    const LauncherInstalls::Record gfnSystemRec{
        .source = QStringLiteral("GeForce NOW"),
        .sessionKey = QStringLiteral("geforcenow:flatpak:com.nvidia.geforcenow"),
        .title = QStringLiteral("GeForce NOW"),
        .installPath = QStringLiteral("/var/lib/flatpak/exports/share/applications/com.nvidia.geforcenow.desktop"),
        .executablePath = QStringLiteral("/usr/bin/flatpak"),
        .extraExecutables = {},
        .launchArguments = {QStringLiteral("run"), QStringLiteral("com.nvidia.geforcenow")},
        .winePrefix = {},
    };
    ProcessSnapshot gfnProc;
    gfnProc.pid = 7003;
    gfnProc.procStart = 100;
    gfnProc.comm = QStringLiteral("geforcenow");
    gfnProc.exePath = QStringLiteral("/app/bin/geforcenow");
    gfnProc.flatpakAppId = QStringLiteral("com.nvidia.geforcenow");
    const auto gfnMatches = LauncherInstalls::matchProcesses({gfnProc}, {gfnSystemRec});
    QCOMPARE(gfnMatches.size(), 1);
    QCOMPARE(gfnMatches.first().gamePath, gfnSystemRec.sessionKey);

    // Partial scans preserve previously cached games while adding newly discovered ones.
    const QString partialDb = root.filePath("partial-model.sqlite3");
    LauncherGameModel partialModel(
        {QStringLiteral("Bottles"), QStringLiteral("bottles"), {}, {}}, partialDb);
    LauncherScanResult initial;
    initial.roots = {root.filePath("bottles")};
    initial.games.append(LauncherGameRecord{
        .gameId = QStringLiteral("bottles:native:g:a"),
        .title = QStringLiteral("Cached Game"),
        .path = root.filePath("bottles/a"),
    });
    partialModel.applyScan(initial);
    QCOMPARE(partialModel.rowCount(), 1);

    LauncherScanResult partialScan;
    partialScan.roots = initial.roots;
    partialScan.partial = true;
    partialScan.games.append(LauncherGameRecord{
        .gameId = QStringLiteral("bottles:native:g:b"),
        .title = QStringLiteral("New Game"),
        .path = root.filePath("bottles/b"),
    });
    partialModel.applyScan(partialScan);
    QCOMPARE(partialModel.rowCount(), 2);

    const ConsoleDefinition* n3ds = ConsoleCatalog::find(QStringLiteral("3DS"));
    QVERIFY(n3ds != nullptr);
    QCOMPARE(n3ds->id, QStringLiteral("3ds"));
    QVERIFY(n3ds->standaloneExecutables.contains(QStringLiteral("azahar")));
    QVERIFY(n3ds->standaloneExecutables.contains(QStringLiteral("citra")));
    const ConsoleDefinition* ogXbox = ConsoleCatalog::find(QStringLiteral("Xbox"));
    QVERIFY(ogXbox != nullptr);
    QVERIFY(ogXbox->standaloneExecutables.contains(QStringLiteral("xemu")));
    QVERIFY(!ogXbox->dedicatedSource);
  }
}
