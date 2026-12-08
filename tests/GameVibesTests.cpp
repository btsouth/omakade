#include "app/AppSettings.h"
#include "guide/ResidentGuide.h"
#include "launch/GameLauncher.h"
#include "library/GameRoles.h"
#include "library/GameStopService.h"
#include "library/LauncherGameModel.h"
#include "sources/vibes/GameVibesScanner.h"
#include "tracking/GameWindowTagger.h"
#include "tracking/ProcFs.h"
#include "tracking/WindowSession.h"

#include <QDir>
#include <QFile>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>

namespace {
bool write(const QString& path, const QByteArray& contents, bool executable = false) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) return false;
  file.close();
  return !executable ||
         QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

QByteArray read(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// A hyprctl that answers from files in its own folder: clients.json for `-j clients`, and
// every eval appended to evals. With close-removes present, a close empties the clients.
const QByteArray kFakeHyprctl =
    "#!/bin/sh\n"
    "dir=\"$(dirname \"$0\")\"\n"
    "if [ \"$1\" = -j ] && [ \"$2\" = clients ]; then cat \"$dir/clients.json\"; exit 0; fi\n"
    "if [ \"$1\" = -j ] && [ \"$2\" = activewindow ]; then echo '{}'; exit 0; fi\n"
    "if [ \"$1\" = eval ]; then printf '%s\\n' \"$2\" >> \"$dir/evals\";\n"
    "  [ -f \"$dir/close-removes\" ] && echo '[]' > \"$dir/clients.json\"; echo ok; exit 0; fi\n"
    "exit 1\n";

QByteArray client(const QString& address, const QString& windowClass, qint64 pid) {
  return QJsonDocument(QJsonArray{QJsonObject{{"address", address},
                                              {"class", windowClass},
                                              {"initialClass", windowClass},
                                              {"mapped", true},
                                              {"pid", pid},
                                              {"title", "Game Vibes"}}})
      .toJson(QJsonDocument::Compact);
}

// Running and not stopped: the state field of /proc/<pid>/stat.
char processState(qint64 pid) {
  const QByteArray stat = read(QStringLiteral("/proc/%1/stat").arg(pid));
  const qsizetype end = stat.lastIndexOf(')');
  return end < 0 || stat.size() < end + 3 ? '?' : stat.at(end + 2);
}

const QString kBrowserClass = QStringLiteral("chrome-127.0.0.1__game-vibes-Default");
} // namespace

class GameVibesTests final : public QObject {
  Q_OBJECT

private:
  QTemporaryDir m_bin;
  QByteArray m_path;

  QString binFile(const QString& name) const { return m_bin.filePath(name); }
  void serveClients(const QByteArray& json) { QVERIFY(write(binFile("clients.json"), json)); }

private slots:
  void initTestCase() {
    QVERIFY(m_bin.isValid());
    QVERIFY(write(binFile("hyprctl"), kFakeHyprctl, true));
    m_path = qgetenv("PATH");
    qputenv("PATH", m_bin.path().toLocal8Bit() + ':' + m_path);
    // Launch logs go to a private state folder.
    qputenv("XDG_STATE_HOME", m_bin.filePath("state").toLocal8Bit());
  }
  void init() {
    QFile::remove(binFile("evals"));
    QFile::remove(binFile("close-removes"));
    serveClients("[]");
  }
  void cleanupTestCase() { qputenv("PATH", m_path); }

  void readsShippedAndUserGames() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString launcher = root.filePath("bin/omarchy-games-vibes-launch");
    QVERIFY(write(launcher, "#!/bin/sh\n", true));
    const QString shipped = root.filePath("omarchy/default/games/vibes");
    const QString user = root.filePath("home/Games/vibes");
    QVERIFY(write(shipped + "/cards/index.html", "<title>Shipped Cards</title>"));
    QVERIFY(write(shipped + "/cards/icon.svg", "<svg/>"));
    QVERIFY(write(shipped + "/checkmate/index.html", "<html><body>no title</body></html>"));
    QVERIFY(write(shipped + "/neon-swarm/index.html", "<title>Neon Swarm</title>"));
    // A controller read past the part read for the title still counts.
    QVERIFY(write(shipped + "/racer/index.html",
                  "<title>Racer</title>" + QByteArray(20 * 1024, ' ') + "navigator.getGamepads()"));
    QVERIFY(write(shipped + "/Bad_Name/index.html", "<title>Bad</title>"));
    QVERIFY(QDir().mkpath(shipped + "/empty"));
    // The user's own copy replaces the shipped game of its name.
    QVERIFY(write(user + "/cards/index.html",
                  "<TITLE> My  Cards &amp; Co </TITLE><meta content=\"Draw &#39;three&#39;\" name=\"description\">"));
    // A linked folder and a linked page are not listed, but still replace the shipped game.
    QVERIFY(write(root.filePath("elsewhere/checkmate/index.html"), "<title>Linked</title>"));
    QVERIFY(QFile::link(root.filePath("elsewhere/checkmate"), user + "/checkmate"));
    QVERIFY(write(root.filePath("elsewhere/page.html"), "<title>Linked page</title>"));
    QVERIFY(QDir().mkpath(user + "/neon-swarm"));
    QVERIFY(QFile::link(root.filePath("elsewhere/page.html"), user + "/neon-swarm/index.html"));
    // A linked folder of a new name is not listed either.
    QVERIFY(QFile::link(root.filePath("elsewhere/checkmate"), user + "/linked-only"));

    const GameVibesScanner::Options options{.launcher = launcher,
                                            .shippedDirectory = shipped,
                                            .userDirectory = user,
                                            .workingDirectory = root.filePath("home")};
    const LauncherScanResult result = GameVibesScanner::scan(options);
    QVERIFY(!result.incomplete);
    QVERIFY(result.roots.contains(launcher));
    QStringList ids;
    for (const auto& game : result.games) ids.append(game.gameId);
    QCOMPARE(ids, (QStringList{"cards", "racer"}));
    const LauncherGameRecord cards = result.games.at(0);
    QCOMPARE(cards.title, QStringLiteral("My Cards & Co"));
    QCOMPARE(cards.subtitle, QStringLiteral("Draw 'three'"));
    QCOMPARE(cards.path, QDir::cleanPath(user + "/cards"));
    QVERIFY(cards.coverPath.isEmpty()); // The shipped icon belongs to the shipped game.
    QCOMPARE(cards.executable, launcher);
    QCOMPARE(cards.arguments, QStringList{"cards"});
    QCOMPARE(cards.directory, root.filePath("home"));
    QVERIFY(cards.keyboardOnly);
    QVERIFY(!result.games.at(1).keyboardOnly);
    QCOMPARE(result.games.at(1).title, QStringLiteral("Racer"));

    // Without the user's games, the shipped ones are listed with their icons, and a page
    // with no title is named by its folder.
    QVERIFY(QDir(user).removeRecursively());
    const LauncherScanResult shippedOnly = GameVibesScanner::scan(options);
    ids.clear();
    for (const auto& game : shippedOnly.games) ids.append(game.gameId);
    QCOMPARE(ids, (QStringList{"cards", "checkmate", "neon-swarm", "racer"}));
    QCOMPARE(shippedOnly.games.at(0).coverPath, shipped + "/cards/icon.svg");
    QCOMPARE(shippedOnly.games.at(1).title, QStringLiteral("checkmate"));
  }

  void findsNothingWithoutTheLauncher() {
    QTemporaryDir root;
    QVERIFY(write(root.filePath("vibes/cards/index.html"), "<title>Cards</title>"));
    const LauncherScanResult result =
        GameVibesScanner::scan({.launcher = root.filePath("missing"),
                                .shippedDirectory = root.filePath("vibes"),
                                .userDirectory = {},
                                .workingDirectory = {}});
    QVERIFY(result.roots.isEmpty());
    QVERIFY(result.games.isEmpty());
    QVERIFY(GameVibesScanner::scan({}).roots.isEmpty());
  }

  void readsTitlesAndDescriptions() {
    auto info = GameVibesScanner::pageInfo("<title>A &lt;b&gt; &#x41;&#66;</title>");
    QCOMPARE(info.title, QStringLiteral("A <b> AB"));
    QVERIFY(info.description.isEmpty());
    info = GameVibesScanner::pageInfo(
        "<meta name='description' content='Single &quot;quoted&quot;'><title lang=\"en\">\n  Two\n  lines\n</title>");
    QCOMPARE(info.title, QStringLiteral("Two lines"));
    QCOMPARE(info.description, QStringLiteral("Single \"quoted\""));
    info = GameVibesScanner::pageInfo("<meta name=\"viewport\" content=\"width\"><p>no title</p>");
    QVERIFY(info.title.isEmpty());
    QVERIFY(info.description.isEmpty());
    info = GameVibesScanner::pageInfo("<title>" + QByteArray(500, 'x') + "</title>");
    QCOMPARE(info.title.size(), 128);
    QVERIFY(GameVibesScanner::validName("neon-swarm"));
    QVERIFY(!GameVibesScanner::validName("-dash"));
    QVERIFY(!GameVibesScanner::validName("Upper"));
    QVERIFY(!GameVibesScanner::validName("a/b"));
  }

  void settingTurnsOnByItselfAndSurvivesBackups() {
    QTemporaryDir root;
    {
      AppSettings settings(root.filePath("config.toml"));
      QVERIFY(settings.gameVibesAutoEnabled());
      QVERIFY(!settings.gameVibesEnabled());
      settings.setGameVibesEnabled(false);
    }
    QVERIFY(read(root.filePath("config.toml")).contains("game_vibes_enabled = false"));
    AppSettings reread(root.filePath("config.toml"));
    QVERIFY(!reread.gameVibesAutoEnabled());
    QVERIFY(!reread.gameVibesEnabled());
    const QJsonObject saved = reread.backupSettings();
    QCOMPARE(saved.value("game_vibes_enabled").toBool(true), false);
    QCOMPARE(saved.value("game_vibes_auto").toBool(true), false);
    AppSettings restored(root.filePath("restored.toml"));
    QVERIFY(restored.applyBackupSettings(saved, true));
    QVERIFY(!restored.gameVibesAutoEnabled());
    // An archive from before this setting leaves it as it was.
    QJsonObject older = saved;
    older.remove("game_vibes_enabled");
    older.remove("game_vibes_auto");
    AppSettings untouched(root.filePath("untouched.toml"));
    QVERIFY(untouched.applyBackupSettings(older, false));
    QVERIFY(untouched.gameVibesAutoEnabled());
  }

  // Screen readers hear what the couch card shows.
  void cardDescriptionSaysKeyboard() {
    QFile script(QStringLiteral(OMAKADE_SOURCE_DIR "/qml/components/GameAccessibility.js"));
    QVERIFY(script.open(QIODevice::ReadOnly));
    QJSEngine engine;
    const QJSValue loaded = engine.evaluate(QString::fromUtf8(script.readAll()).remove(".pragma library"));
    QVERIFY(!loaded.isError());
    const QJSValue describe = engine.globalObject().property("cardDescription");
    QJSValue game = engine.newObject();
    game.setProperty("source", "Game Vibes");
    QCOMPARE(describe.call({game}).toString(), QStringLiteral("Game Vibes"));
    game.setProperty("keyboardOnly", true);
    QCOMPARE(describe.call({game}).toString(), QStringLiteral("Game Vibes, played with a keyboard"));
  }

  void keyboardFlagSurvivesTheCache() {
    LauncherGameModel model({QStringLiteral("Game Vibes"), QStringLiteral("game_vibes"), {}, {}},
                            QStringLiteral(":memory:"));
    LauncherScanResult scan;
    scan.roots = {"/launcher"};
    scan.games = {{.gameId = "cards", .title = "Cards", .keyboardOnly = true},
                  {.gameId = "racer", .title = "Racer", .keyboardOnly = false}};
    model.applyScan(scan);
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.index(0).data(GameRoles::KeyboardOnly).toBool());
    QVERIFY(!model.index(1).data(GameRoles::KeyboardOnly).toBool());
  }

  void matchesChromiumFamilyWindows() {
    for (const char* browser : {"chrome", "chromium", "brave", "brave-browser", "msedge", "vivaldi",
                                "opera", "helium"})
      QVERIFY2(WindowSession::matchesClass(QString::fromLatin1(browser) + "-127.0.0.1__game-vibes-Default",
                                           "Game Vibes"),
               browser);
    QVERIFY(WindowSession::matchesClass("brave-127.0.0.1__game-vibes-Profile_1", "Game Vibes"));
    QVERIFY(!WindowSession::matchesClass("chrome-127.0.0.1__other-Default", "Game Vibes"));
    QVERIFY(!WindowSession::matchesClass("chrome-127.0.0.2__game-vibes-Default", "Game Vibes"));
    QVERIFY(!WindowSession::matchesClass("firefox", "Game Vibes"));
    QVERIFY(!WindowSession::matchesClass(kBrowserClass, "Steam"));
    // The initial class counts, and a window not yet mapped does not.
    QVERIFY(WindowSession::matches(QJsonObject{{"class", "x"}, {"initialClass", kBrowserClass}}, "Game Vibes"));
    QVERIFY(!WindowSession::matches(QJsonObject{{"class", kBrowserClass}, {"mapped", false}}, "Game Vibes"));
    QVERIFY(!GameLauncher::isDirectSourceName("Game Vibes"));
    QVERIFY(GameLauncher::isWindowSessionSource("Game Vibes"));
    QVERIFY(!GameLauncher::watchesEarlyExit("Game Vibes"));
  }

  void followsTheWindowAndNeverAPid() {
    QTemporaryDir root;
    const QString argv = root.filePath("argv");
    const QString launcher = root.filePath("omarchy-games-vibes-launch");
    QVERIFY(write(launcher,
                  "#!/bin/sh\nprintf '%s|%s\\n' \"$*\" \"$OMARCHY_PATH\" >> '" + argv.toLocal8Bit() + "'\n",
                  true));
    GameLauncher games;
    games.setWindowPollInterval(20);
    games.setWindowSessionTimeout(60000);
    QSignalSpy running(&games, &GameLauncher::gameRunningChanged);
    // The window tagger and the guide reread the tracked games on this signal.
    QSignalSpy changed(&games, &GameLauncher::trackedGamesChanged);
    const auto target = [&](const QString& id) {
      return LauncherGameModel::launchTarget(
          {.gameId = id, .executable = launcher, .arguments = {id}, .directory = root.path()});
    };
    QVERIFY(games.launch("Game Vibes", "cards", false, {}, {}, target("cards")));
    QTRY_COMPARE(read(argv), QByteArray("cards|" + GameVibesScanner::omarchyRoot().toLocal8Bit() + "\n"));
    // Its pid may be the user's browser, so nothing reports it.
    QCOMPARE(games.lastLaunchedPid(), 0);
    QTest::qWait(60);
    QVERIFY(games.trackedGames().isEmpty());
    QVERIFY(!games.gameRunning());
    QCOMPARE(changed.size(), 1);

    serveClients(client("0x5a", "brave-127.0.0.1__game-vibes-Default", 4242));
    QTRY_COMPARE(games.trackedGames().size(), 1);
    QVariantMap session = games.trackedGames().first().toMap();
    QCOMPARE(session.value("kind").toString(), QStringLiteral("window"));
    QCOMPARE(session.value("address").toString(), QStringLiteral("0x5a"));
    QCOMPARE(session.value("appId").toString(), QStringLiteral("cards"));
    QCOMPARE(session.value("path").toString(), QStringLiteral("cards"));
    QVERIFY(!session.contains("pid"));
    QVERIFY(!session.contains("procStart"));
    QVERIFY(games.gameRunning());
    QCOMPARE(running.size(), 1);
    QCOMPARE(changed.size(), 2);
    // Omarchy tags the Game Vibes window itself; with no pid, Omakade's tagger leaves it.
    QVERIFY(GameWindowTagger::trackedForTagging(games.trackedGames()).isEmpty());

    // Another game while the window is open switches that window rather than adding one.
    QVERIFY(games.launch("Game Vibes", "neon-swarm", false, {}, {}, target("neon-swarm")));
    QTRY_VERIFY(read(argv).endsWith("neon-swarm|" + GameVibesScanner::omarchyRoot().toLocal8Bit() + "\n"));
    QCOMPARE(games.trackedGames().size(), 1);
    session = games.trackedGames().first().toMap();
    QCOMPARE(session.value("appId").toString(), QStringLiteral("neon-swarm"));
    QCOMPARE(session.value("address").toString(), QStringLiteral("0x5a"));
    QTest::qWait(80);
    QCOMPARE(changed.size(), 3);

    // A compositor that does not answer changes nothing.
    QVERIFY(write(binFile("clients.json"), "not json"));
    QTest::qWait(80);
    QCOMPARE(games.trackedGames().size(), 1);
    QCOMPARE(changed.size(), 3);

    serveClients("[]");
    QTRY_VERIFY(games.trackedGames().isEmpty());
    QVERIFY(!games.gameRunning());
    QCOMPARE(running.size(), 2);
    QCOMPARE(changed.size(), 4);
  }

  void saysWhenTheWindowNeverOpened() {
    QTemporaryDir root;
    const QString launcher = root.filePath("omarchy-games-vibes-launch");
    QVERIFY(write(launcher, "#!/bin/sh\necho \"No game called $1 in Game Vibes\" >&2\nexit 1\n", true));
    GameLauncher games;
    games.setWindowPollInterval(20);
    games.setWindowSessionTimeout(300);
    QSignalSpy failed(&games, &GameLauncher::gameClosedEarly);
    QSignalSpy changed(&games, &GameLauncher::trackedGamesChanged);
    QVERIFY(games.launch("Game Vibes", "ghost", false, {}, {},
                         LauncherGameModel::launchTarget(
                             {.gameId = "ghost", .executable = launcher, .arguments = {"ghost"}, .directory = root.path()})));
    QVERIFY(games.lastError().isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
    const QVariantMap game = failed.first().first().toMap();
    QCOMPARE(game.value("source").toString(), QStringLiteral("Game Vibes"));
    QCOMPARE(game.value("appId").toString(), QStringLiteral("ghost"));
    QCOMPARE(game.value("reason").toString(), QStringLiteral("notOpened"));
    QVERIFY2(game.value("message").toString().contains("No game called ghost in Game Vibes"),
             qPrintable(game.value("message").toString()));
    QVERIFY(games.lastError().contains("No game called ghost"));
    QVERIFY(games.trackedGames().isEmpty());
    QCOMPARE(changed.size(), 2);
  }

  void refusesLaunchOptionsFromTheLibrary() {
    GameLauncher games;
    const QString launcher = m_bin.filePath("hyprctl");
    QVERIFY(!games.launch("Game Vibes", "cards", false, {}, {},
                          LauncherGameModel::launchTarget({.gameId = "cards", .executable = launcher,
                                                           .arguments = {"--new", "cards"},
                                                           .directory = m_bin.path()})));
    QVERIFY(games.lastError().contains("Rescan Game Vibes"));
  }

  void quittingOmakadeLeavesTheLaunchRunning() {
    QTemporaryDir root;
    const QString pidFile = root.filePath("pid");
    const QString launcher = root.filePath("omarchy-games-vibes-launch");
    QVERIFY(write(launcher, "#!/bin/sh\necho $$ > '" + pidFile.toLocal8Bit() + "'\nexec sleep 30\n", true));
    qint64 pid = 0;
    {
      GameLauncher games;
      QVERIFY(games.launch("Game Vibes", "cards", false, {}, {},
                           LauncherGameModel::launchTarget(
                               {.gameId = "cards", .executable = launcher, .arguments = {"cards"}, .directory = root.path()})));
      QTRY_VERIFY((pid = read(pidFile).trimmed().toLongLong()) > 0);
    }
    QTest::qWait(50);
    QVERIFY(ProcFs::processRunning(pid));
    ::kill(pid, SIGTERM);
  }

  // A sentinel stands in for the user's browser: it owns the Game Vibes window and runs
  // from the game's own folder. Library Stop closes that window once and signals nothing.
  void libraryStopClosesOnlyTheWindow() {
    QTemporaryDir folder;
    QProcess browser;
    browser.setWorkingDirectory(folder.path());
    browser.start("sleep", {"60"});
    QVERIFY(browser.waitForStarted());
    const qint64 pid = browser.processId();
    QVERIFY(write(binFile("close-removes"), ""));
    serveClients(client("0x5a", kBrowserClass, pid));

    GameStopService stop;
    stop.setGracePeriodMs(0);
    const QVariantMap row{{"title", "Cards"}, {"source", "Game Vibes"}, {"appId", "cards"},
                          {"installPath", folder.path()}, {"runner", ""}, {"flatpak", false},
                          {"launchTarget", "{}"}};
    stop.setRowsProvider([row] { return QVariantList{row}; });
    QVariantList sessions{QVariantMap{{"kind", "window"}, {"source", "Game Vibes"}, {"appId", "cards"},
                                      {"address", "0x5a"}, {"windowClass", kBrowserClass}}};
    stop.setWindowSessions([&sessions] { return sessions; });
    // The game's folder never names a process for it.
    QVERIFY(GameStopService::identityFor(row).installPath.isEmpty());
    QCOMPARE(stop.preview(row).size(), 1);
    QCOMPARE(stop.liveGames().size(), 1);
    // Its confirmation promises a close, never a forced end.
    QCOMPARE(GameStopService::confirmHeading({row}), QStringLiteral("Omakade will close:"));
    QCOMPARE(GameStopService::confirmHeading(stop.liveGames()), QStringLiteral("Omakade will close:"));
    const QVariantMap steam{{"source", "Steam"}, {"appId", "620"}};
    QVERIFY(GameStopService::confirmHeading({row, steam}).contains("forced"));
    QVERIFY(GameStopService::confirmHeading({}).contains("forced"));
    QSignalSpy finished(&stop, &GameStopService::finished);
    QVERIFY(stop.stop(row));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QList<QByteArray> evals = read(binFile("evals")).trimmed().split('\n');
    QCOMPARE(evals.size(), 1);
    QCOMPARE(evals.first(), WindowSession::closeScript("0x5a").toUtf8());
    QTest::qWait(100);
    QVERIFY(browser.state() == QProcess::Running);
    QVERIFY(processState(pid) != 'T' && processState(pid) != 'Z');

    // Another game, or no followed window, has nothing to stop.
    QVariantMap other = row;
    other.insert("appId", "checkmate");
    QVERIFY(stop.preview(other).isEmpty());
    QVERIFY(!stop.stop(other));
    sessions.clear();
    QVERIFY(stop.preview(row).isEmpty());
    QVERIFY(!stop.stop(row));
    browser.kill();
    browser.waitForFinished();
  }

  void closeWaitsForAWindowThatIsStillThisGames() {
    serveClients(client("0x5a", "firefox", 4242));
    QCOMPARE(WindowSession::close("0x5a", "Game Vibes", 100), WindowSession::CloseResult::NotFound);
    QVERIFY(!QFile::exists(binFile("evals")));
    serveClients(client("0x5a", kBrowserClass, 4242));
    QCOMPARE(WindowSession::close("0x5a", "Game Vibes", 100), WindowSession::CloseResult::StillOpen);
    QVERIFY(write(binFile("close-removes"), ""));
    QCOMPARE(WindowSession::close("0x5a", "Game Vibes", 1000), WindowSession::CloseResult::Closed);
    QCOMPARE(read(binFile("evals")).count('\n'), 2);
    QCOMPARE(WindowSession::close("not-an-address", "Game Vibes", 100), WindowSession::CloseResult::NotFound);
  }

  void residentGuideMatchesTheWindowByAddress() {
    const QJsonArray published{QJsonObject{{"kind", "window"}, {"source", "Game Vibes"}, {"appId", "cards"},
                                           {"address", "0x5a"}, {"pid", 4242}, {"procStart", 7}}};
    const QJsonArray clients = QJsonDocument::fromJson(client("0x5a", kBrowserClass, 4242)).array();
    const QJsonObject focused{{"address", "0x5a"}, {"pid", 4242}};
    QVariantMap session = ResidentGuide::windowSession(published, clients, focused, true);
    QCOMPARE(session.value("appId").toString(), QStringLiteral("cards"));
    // Whatever was published with it, no pid comes out to pause or signal.
    QVERIFY(!session.contains("pid"));
    QVERIFY(!session.contains("procStart"));
    const QJsonObject elsewhere{{"address", "0x77"}, {"pid", 4242}};
    QVERIFY(ResidentGuide::windowSession(published, clients, elsewhere, true).isEmpty());
    QCOMPARE(ResidentGuide::windowSession(published, clients, elsewhere, false).value("appId").toString(),
             QStringLiteral("cards"));
    // Another window at that address, or no window, is not the game.
    const QJsonArray otherClass = QJsonDocument::fromJson(client("0x5a", "firefox", 4242)).array();
    QVERIFY(ResidentGuide::windowSession(published, otherClass, focused, false).isEmpty());
    QVERIFY(ResidentGuide::windowSession(published, {}, focused, false).isEmpty());
    // A process session is never a window session.
    const QJsonArray process{QJsonObject{{"source", "Manual"}, {"pid", 4242}, {"address", "0x5a"}}};
    QVERIFY(ResidentGuide::windowSession(process, clients, focused, false).isEmpty());
  }
};

QTEST_GUILESS_MAIN(GameVibesTests)
#include "GameVibesTests.moc"
