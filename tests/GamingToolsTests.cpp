#include "app/AppSettings.h"
#include "backup/BackupArchive.h"
#include "backup/BackupDatabase.h"
#include "backup/BackupManager.h"
#include "backup/BackupSnapshot.h"
#include "guide/GuideActions.h"
#include "guide/ResidentGuide.h"
#include "launch/GameLauncher.h"
#include "launch/GamingTools.h"
#include "theme/OmarchyTheme.h"
#include "tracking/GameStop.h"
#include "tracking/ProcFs.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>
#include <csignal>

namespace {

void writeScript(const QString& path, const QByteArray& body) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write("#!/bin/sh\n" + body);
  file.close();
  QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
}

QStringList lines(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  QStringList result = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
  if (!result.isEmpty() && result.last().isEmpty()) result.removeLast();
  return result;
}

QString envValue(const QStringList& environment, const QString& name) {
  for (const QString& line : environment)
    if (line.startsWith(name + QLatin1Char('='))) return line.mid(name.size() + 1);
  return {};
}

bool hasMango(const QStringList& environment) {
  for (const QString& line : environment)
    if (line.startsWith(QStringLiteral("MANGOHUD"))) return true;
  return false;
}

const QByteArray kMonitors = R"([
  {"name":"DP-1","width":2560,"height":1440,"refreshRate":143.856,"transform":0,"focused":false},
  {"name":"eDP-1","width":1920,"height":1080,"refreshRate":59.94,"transform":0,"focused":true},
  {"name":"HDMI-A-1","width":1200,"height":1920,"refreshRate":60.0,"transform":3,"focused":false}
])";

} // namespace

// The controller state ThemedComboBox reads.
class FakeController : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool driving READ driving NOTIFY drivingChanged)
public:
  bool driving() const { return false; }
signals:
  void drivingChanged();
};

class GamingToolsTests : public QObject {
  Q_OBJECT

  QTemporaryDir m_temp;
  QString m_bin;      // fake gamemoderun, mangohud and gamescope
  QString m_noScope;  // the same without gamescope
  QString m_records;
  QByteArray m_path;

  // Every fake tool and the game write their arguments and environment, then the tools
  // run what follows them. Each record appears whole, renamed into place, and the
  // environment last: the test waits for it, then reads the rest.
  void makeTools(const QString& directory, bool withGamescope) {
    QDir().mkpath(directory);
    const QByteArray record =
        "name=\"$TOOLS_RECORDS/$(basename \"$0\")\"\n"
        "printf '%s\\n' \"$@\" > \"$name.argv.part\" && mv \"$name.argv.part\" \"$name.argv\"\n"
        "env > \"$name.env.part\" && mv \"$name.env.part\" \"$name.env\"\n";
    writeScript(directory + "/gamemoderun", record + "exec \"$@\"\n");
    writeScript(directory + "/mangohud", record + "exec \"$@\"\n");
    if (withGamescope)
      writeScript(directory + "/gamescope",
                  record + "while [ \"$#\" -gt 0 ] && [ \"$1\" != -- ]; do shift; done\nshift\nexec \"$@\"\n");
    // The game, an emulator and Flatpak only record, and keep MangoHud's settings.
    const QByteArray game =
        "[ -n \"$MANGOHUD_CONFIGFILE\" ] && cp \"$MANGOHUD_CONFIGFILE\" \"$TOOLS_RECORDS/$(basename \"$0\").conf\"\n" +
        record +
        // Runs until the test is done looking, so its launch files are still there.
        "i=0; while [ ! -e \"$TOOLS_RECORDS/release\" ] && [ $i -lt 100 ]; do sleep 0.05; i=$((i+1)); done\n"
        "exit 0\n";
    writeScript(directory + "/game", game);
    writeScript(directory + "/retroarch", game);
    writeScript(directory + "/flatpak", game);
  }

  void clearRecords() {
    release();
    QDir(m_records).removeRecursively();
    QDir().mkpath(m_records);
  }
  void release() {
    if (!QDir(m_records).exists()) return;
    QFile file(m_records + "/release");
    if (file.open(QIODevice::WriteOnly)) file.close();
  }

  // A stand-in for Gamescope: named like it, ignores a polite stop, writes down that it got
  // one, and closes once its game has, as Gamescope does.
  struct FakeGamescope {
    QProcess process;
    qint64 pid = 0, start = -1;
    ProcessSnapshot game, display;
  };
  void startFakeGamescope(FakeGamescope& fake, const QString& mark) {
    const QString name = m_temp.filePath("gamescope-wl");
    const QString display = m_temp.filePath("Xwayland");
    QFile::remove(name);
    QFile::remove(display);
    QVERIFY(QFile::link(QStandardPaths::findExecutable(QStringLiteral("sh")), name));
    // Its display server, named like Gamescope's Xwayland. Gamescope ends it once the game
    // has ended, and writes down how it ended: 137 for that, 143 for a stop sent to it.
    QVERIFY(QFile::link(QStandardPaths::findExecutable(QStringLiteral("sleep")), display));
    fake.process.start(name, {QStringLiteral("-c"), QStringLiteral(
        "trap 'echo got >> \"%1\"' TERM; \"%2\" 30 & x=$!; sleep 30 & wait $!; "
        "kill -KILL $x 2>/dev/null; wait $x; echo $? > \"%1.display\"; wait").arg(mark, display)});
    QVERIFY(fake.process.waitForStarted());
    fake.pid = fake.process.processId();
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
      for (const auto& process : ProcFs::listProcesses()) {
        if (process.pid == fake.pid) fake.start = process.procStart;
        if (process.parentPid == fake.pid && process.comm == QStringLiteral("sleep")) fake.game = process;
        if (process.parentPid == fake.pid && process.comm == QStringLiteral("Xwayland")) fake.display = process;
      }
      return fake.start >= 0 && fake.game.pid > 0 && fake.display.pid > 0;
    }()), 5000);
  }

private slots:
  void initTestCase() {
    QVERIFY(m_temp.isValid());
    m_bin = m_temp.filePath("bin");
    m_noScope = m_temp.filePath("bin-no-gamescope");
    m_records = m_temp.filePath("records");
    makeTools(m_bin, true);
    makeTools(m_noScope, false);
    qputenv("TOOLS_RECORDS", m_records.toUtf8());
    qputenv("XDG_DATA_HOME", m_temp.filePath("data").toUtf8());
    qputenv("XDG_STATE_HOME", m_temp.filePath("state").toUtf8());
    qputenv("XDG_CONFIG_HOME", m_temp.filePath("config").toUtf8());
    qunsetenv("MANGOHUD");
    qunsetenv("MANGOHUD_CONFIG");
    qunsetenv("MANGOHUD_CONFIGFILE");
    m_path = qgetenv("PATH");
  }

  void init() {
    qputenv("PATH", m_bin.toUtf8() + ':' + m_path);
    clearRecords();
  }

  void cleanup() { release(); }
  void cleanupTestCase() { qputenv("PATH", m_path); }

  void displayUsesPhysicalPixelsAndRoundedRefresh() {
    const auto focused = GamingTools::display(kMonitors);
    QCOMPARE(focused.width, 1920);
    QCOMPARE(focused.height, 1080);
    QCOMPARE(focused.refresh, 60);
    const auto named = GamingTools::display(kMonitors, QStringLiteral("DP-1"));
    QCOMPARE(named.width, 2560);
    QCOMPARE(named.refresh, 144);
    // A display turned on its side shows its mode the other way up.
    const auto rotated = GamingTools::display(
        R"([{"name":"X","width":1920,"height":1200,"refreshRate":60,"transform":1,"focused":true}])");
    QCOMPARE(rotated.width, 1200);
    QCOMPARE(rotated.height, 1920);
    QCOMPARE(GamingTools::display(kMonitors, QStringLiteral("HDMI-A-1")).width, 1920);
    QVERIFY(!GamingTools::display(kMonitors, QStringLiteral("missing")).valid());
    QVERIFY(!GamingTools::display("not json").valid());
  }

  void perGameChoiceBeatsDefaultAndMissingToolIsIgnored() {
    const GamingTools::Installed all{true, true, true};
    auto plan = GamingTools::resolve({}, true, true, all);
    QVERIFY(plan.gamemode && plan.overlay && !plan.gamescope); // no Gamescope default
    plan = GamingTools::resolve({"off", "off", "on"}, true, true, all);
    QVERIFY(!plan.gamemode && !plan.overlay && plan.gamescope);
    plan = GamingTools::resolve({"on", "on", ""}, false, false, all);
    QVERIFY(plan.gamemode && plan.overlay && !plan.gamescope);
    plan = GamingTools::resolve({"on", "on", "on"}, true, true, {});
    QVERIFY(!plan.gamemode && !plan.overlay && !plan.gamescope);
  }

  // Every combination of the three tools for a native game, an emulator and a Flatpak
  // emulator, as Omakade starts them.
  void commandTable_data() {
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("program");
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<bool>("gamemode");
    QTest::addColumn<bool>("overlay");
    QTest::addColumn<bool>("gamescope");
    const struct {
      const char* name;
      QString source, program;
      QStringList arguments;
    } kinds[] = {
        {"native", QStringLiteral("Manual"), QStringLiteral("game"), {QStringLiteral("--level"), QStringLiteral("one two")}},
        {"emulator", QStringLiteral("RetroArch"), QStringLiteral("retroarch"), {QStringLiteral("-L"), QStringLiteral("/cores/snes.so"), QStringLiteral("/roms/a game.sfc")}},
        {"flatpak", QStringLiteral("RetroArch"), QStringLiteral("flatpak"), {QStringLiteral("run"), QStringLiteral("org.libretro.RetroArch"), QStringLiteral("/roms/a game.sfc")}},
    };
    for (const auto& kind : kinds)
      for (int mask = 0; mask < 8; ++mask)
        QTest::addRow("%s-gm%d-hud%d-gs%d", kind.name, mask & 1, (mask >> 1) & 1, (mask >> 2) & 1)
            << kind.source << kind.program << kind.arguments << bool(mask & 1) << bool(mask & 2)
            << bool(mask & 4);
  }

  void commandTable() {
    QFETCH(QString, source);
    QFETCH(QString, program);
    QFETCH(QStringList, arguments);
    QFETCH(bool, gamemode);
    QFETCH(bool, overlay);
    QFETCH(bool, gamescope);
    // MangoHud set in the user's own environment must not reach Gamescope either.
    qputenv("MANGOHUD", "1");
    qputenv("MANGOHUD_CONFIG", "fps");
    const auto restore = qScopeGuard([] { qunsetenv("MANGOHUD"); qunsetenv("MANGOHUD_CONFIG"); });
    GameLauncher launcher;
    launcher.setSetupDatabase(m_temp.filePath("table.sqlite"));
    launcher.setMonitorsReader([] { return kMonitors; });
    const QVariantMap game{{"source", source}, {"appId", QTest::currentDataTag()}};
    QVERIFY(launcher.saveGamingTools(game, gamemode ? "on" : "off", overlay ? "on" : "off",
                                     gamescope ? "on" : ""));
    launcher.m_launchIdentity = {{"source", source}, {"appId", game.value("appId")}};
    launcher.m_launchToolsKey = GameLauncher::setupKey(game);
    const QString inner = m_bin + QLatin1Char('/') + program;
    QVERIFY(launcher.startTracked({inner, arguments}));
    // Gamescope writes to its stats file but does not make it.
    const QString stats = launcher.m_launchIdentity.value("gamescopeStats").toString();
    QCOMPARE(stats.isEmpty(), !gamescope);
    if (gamescope) {
      QVERIFY(QFileInfo(stats).isFile());
      QCOMPARE(QFileInfo(stats).permissions() & (QFile::ReadGroup | QFile::ReadOther),
               QFile::Permissions());
    }
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(m_records + "/" + program + ".env"), 5000);

    // The game always gets its own command, and MangoHud's variables, hidden unless the
    // overlay is on. Flatpak emulators keep the hidden MangoHud the guide reads.
    QCOMPARE(lines(m_records + "/" + program + ".argv"), arguments);
    const QStringList gameEnvironment = lines(m_records + "/" + program + ".env");
    QCOMPARE(envValue(gameEnvironment, "MANGOHUD"), QStringLiteral("1"));
    QCOMPARE(envValue(gameEnvironment, "MANGOHUD_CONFIG"),
             overlay ? QStringLiteral("read_cfg") : QStringLiteral("read_cfg,no_display"));
    const QStringList config = lines(m_records + "/" + program + ".conf");
    QVERIFY(!config.isEmpty());
    QCOMPARE(config.contains(QStringLiteral("no_display")), !overlay);
    // MangoHud's launcher, once, only for the overlay: it also reaches OpenGL games.
    QCOMPARE(QFile::exists(m_records + "/mangohud.argv"), overlay);
    if (overlay) QCOMPARE(lines(m_records + "/mangohud.argv"), QStringList{inner} + arguments);

    QCOMPARE(QFile::exists(m_records + "/gamemoderun.argv"), gamemode);
    QCOMPARE(QFile::exists(m_records + "/gamescope.argv"), gamescope);
    if (gamemode)
      QCOMPARE(lines(m_records + "/gamemoderun.argv"),
               (overlay ? QStringList{"mangohud", inner} : QStringList{inner}) + arguments);
    if (!gamescope) return;
    const QStringList outer = lines(m_records + "/gamescope.argv");
    const qsizetype split = outer.indexOf(QStringLiteral("--"));
    QVERIFY(split > 0);
    QCOMPARE(outer.mid(0, 11),
             (QStringList{"-f", "-W", "1920", "-H", "1080", "-w", "1920", "-h", "1080", "-r", "60"}));
    QCOMPARE(outer.at(11), QStringLiteral("--stats-path"));
    QVERIFY(outer.at(12).startsWith(GamingTools::statsDirectory() + "/omakade-"));
    QVERIFY(outer.at(12).endsWith(".stats"));
    QCOMPARE(outer.at(12), stats);
    QStringList expected{QStringLiteral("env")};
    expected << "MANGOHUD=1"
             << (overlay ? QStringLiteral("MANGOHUD_CONFIG=read_cfg")
                         : QStringLiteral("MANGOHUD_CONFIG=read_cfg,no_display"))
             << "MANGOHUD_CONFIGFILE=" + envValue(gameEnvironment, "MANGOHUD_CONFIGFILE");
    if (gamemode) expected << QStringLiteral("gamemoderun");
    if (overlay) expected << QStringLiteral("mangohud");
    expected << inner << arguments;
    QCOMPARE(outer.mid(split + 1), expected);
    // MangoHud never loads into Gamescope itself.
    QVERIFY(!hasMango(lines(m_records + "/gamescope.env")));
    if (gamemode) QVERIFY(hasMango(lines(m_records + "/gamemoderun.env")));
  }

  void missingGamescopeAndLaunchersAreNotWrapped() {
    qputenv("PATH", m_noScope.toUtf8() + ':' + m_path);
    GameLauncher launcher;
    launcher.setSetupDatabase(m_temp.filePath("missing.sqlite"));
    launcher.setGameModeByDefault(true);
    const QVariantMap game{{"source", "Manual"}, {"appId", "scoped"}};
    QVERIFY(launcher.saveGamingTools(game, "", "", "on"));
    launcher.m_launchIdentity = {{"source", "Manual"}, {"appId", "scoped"}};
    launcher.m_launchToolsKey = GameLauncher::setupKey(game);
    QVERIFY(launcher.startTracked({m_noScope + "/game", {}}));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(m_records + "/game.env"), 5000);
    QVERIFY(!QFile::exists(m_records + "/gamescope.argv"));
    QVERIFY(QFile::exists(m_records + "/gamemoderun.argv"));

    // Heroic starts its own game; Omakade adds nothing to it.
    clearRecords();
    qputenv("PATH", m_bin.toUtf8() + ':' + m_path);
    launcher.setMangoHudOverlayByDefault(true);
    launcher.m_launchIdentity = {{"source", "Heroic"}, {"appId", "launcher"}};
    launcher.m_launchToolsKey = GameLauncher::setupKey({{"source", "Heroic"}, {"appId", "launcher"}});
    QVERIFY(launcher.startTracked({m_bin + "/game", {}}));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(m_records + "/game.env"), 5000);
    QVERIFY(!QFile::exists(m_records + "/gamemoderun.argv"));
    QVERIFY(!hasMango(lines(m_records + "/game.env")));
    QVERIFY(!launcher.saveGamingTools({{"source", "Heroic"}, {"appId", "launcher"}}, "on", "", ""));
    QVERIFY(!launcher.saveGamingTools({{"source", "Game Vibes"}, {"appId", "vibe"}}, "on", "", ""));
    // Steam stores per-game choices solely to build its copyable Steam Launch Options line.
    QVERIFY(launcher.saveGamingTools({{"source", "Steam"}, {"appId", "620"}}, "on", "off", "on"));
    const QString steamOptions =
        launcher.gamingTools({{"source", "Steam"}, {"appId", "620"}}).value("steamLaunchOptions").toString();
    QVERIFY(steamOptions.contains(QStringLiteral("gamescope")));
    QVERIFY(steamOptions.contains(QStringLiteral("gamemoderun %command%")));
    QVERIFY(!steamOptions.contains(QStringLiteral("mangohud")));
  }

  // GameMode wraps the game in gamemoderun, a script; whether the game closed at once is
  // still decided by the game's own program.
  void earlyExitStillReportedWithGameMode() {
    const QString falseProgram = QStandardPaths::findExecutable(QStringLiteral("false"));
    QVERIFY(!falseProgram.isEmpty());
    GameLauncher launcher;
    launcher.setSetupDatabase(m_temp.filePath("early.sqlite"));
    launcher.setGameModeByDefault(true);
    QSignalSpy closed(&launcher, &GameLauncher::gameClosedEarly);
    const QString target = QString::fromUtf8(
        QJsonDocument(QJsonObject{{"id", "quits"},
                                  {"executable", falseProgram},
                                  {"directory", m_temp.path()},
                                  {"arguments", QJsonArray{}}})
            .toJson(QJsonDocument::Compact));
    QVERIFY(launcher.launch(QStringLiteral("Manual"), QStringLiteral("quits"), false, {}, {}, target));
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 5000);
    QVERIFY(QFile::exists(m_records + "/gamemoderun.argv"));
  }

  void backupKeepsGamingToolsChoices() {
    const QString original = m_temp.filePath("backup-original.sqlite");
    const QString restored = m_temp.filePath("backup-restored.sqlite");
    {
      GameLauncher launcher;
      launcher.setSetupDatabase(original);
      QVERIFY(launcher.saveGamingTools({{"source", "Dolphin"}, {"appId", "path:/g.iso"}}, "on", "off", "on"));
      QVERIFY(launcher.saveGamingTools({{"source", "Manual"}, {"appId", "doom"}}, "", "on", ""));
    }
    QString error;
    BackupPayload snapshot;
    QVERIFY2(BackupSnapshot::capture(original, {}, &snapshot, &error), qPrintable(error));
    QCOMPARE(snapshot.library.value("launch_tools").toArray().size(), 2);
    const QString archive = m_temp.filePath("tools.omakade-backup");
    QVERIFY2(BackupArchive::write(archive, snapshot, &error), qPrintable(error));
    BackupPayload decoded;
    QVERIFY2(BackupArchive::read(archive, &decoded, &error), qPrintable(error));
    QVERIFY2(BackupDatabase::restore(restored, decoded, BackupDatabase::Mode::Replace, &error),
             qPrintable(error));
    GameLauncher launcher;
    launcher.setSetupDatabase(restored);
    const auto dolphin = launcher.gamingTools({{"source", "Dolphin"}, {"appId", "path:/g.iso"}});
    QCOMPARE(dolphin.value("gamemode").toString(), QStringLiteral("on"));
    QCOMPARE(dolphin.value("mangohud").toString(), QStringLiteral("off"));
    QCOMPARE(dolphin.value("gamescope").toString(), QStringLiteral("on"));
    QCOMPARE(launcher.gamingTools({{"source", "Manual"}, {"appId", "doom"}}).value("mangohud").toString(),
             QStringLiteral("on"));

    // A choice this release does not know is refused rather than imported.
    QJsonObject library = decoded.library;
    QJsonArray rows = library.value("launch_tools").toArray();
    QJsonObject row = rows.first().toObject();
    row.insert("gamescope", "sometimes");
    rows.replace(0, row);
    library.insert("launch_tools", rows);
    BackupPayload bad = decoded;
    bad.library = library;
    const QString badArchive = m_temp.filePath("bad.omakade-backup");
    QVERIFY(!BackupArchive::write(badArchive, bad, &error));
    QVERIFY2(error.contains(QStringLiteral("gaming tools")), qPrintable(error));

    // A library without choices leaves the table out, so older releases can still read it.
    { GameLauncher fresh; fresh.setSetupDatabase(m_temp.filePath("empty.sqlite")); }
    BackupPayload empty;
    QVERIFY2(BackupSnapshot::capture(m_temp.filePath("empty.sqlite"), {}, &empty, &error), qPrintable(error));
    QVERIFY(!empty.library.contains("launch_tools"));
  }

  // Under Gamescope the window belongs to Gamescope and the recorder follows the game it
  // started, so the guide matches a session that runs under the window's process.
  void guideMatchesSessionUnderWindowProcess() {
    QProcess wrapper;
    wrapper.start(QStringLiteral("sh"), {QStringLiteral("-c"), QStringLiteral("sleep 30 & wait")});
    QVERIFY(wrapper.waitForStarted());
    const qint64 wrapperPid = wrapper.processId();
    ProcessSnapshot child;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
      for (const auto& process : ProcFs::listProcesses())
        if (process.parentPid == wrapperPid && process.comm == QStringLiteral("sleep")) {
          child = process;
          return true;
        }
      return false;
    }()), 5000);
    const QVariantList candidates{QVariantMap{{"pid", child.pid}, {"procStart", child.procStart}, {"path", "/roms/game"}}};
    QHash<qint64, qint64> parents;
    for (const auto& process : ProcFs::listProcesses()) parents.insert(process.pid, process.parentPid);
    const auto noPrefix = [](qint64) { return std::optional<ResidentGuide::WindowProcess>{}; };
    qint64 launcherPid = -1;
    const auto session = [&](const QVariantList& sessions, const QJsonArray& windows, qint64 focused) {
      return ResidentGuide::processSession(sessions, windows, focused, noPrefix, &ProcFs::processAlive,
                                           [&](qint64 pid) { return pid == launcherPid; }, parents,
                                           [&](qint64 pid) { return pid == wrapperPid; });
    };
    const QJsonArray clients{QJsonObject{{"pid", wrapperPid}}};
    // A non-wrapper ancestor (such as a terminal or shell that launched an emulator) must never
    // be adopted as the game's window owner when using the production wrapper check.
    QVERIFY(ResidentGuide::processSession(candidates, clients, wrapperPid, noPrefix,
                                          &ProcFs::processAlive,
                                          [&](qint64 pid) { return pid == launcherPid; }, parents,
                                          &ResidentGuide::isWrapperPid)
                .isEmpty());
    // Focused, and behind another window.
    const auto focused = session(candidates, clients, wrapperPid);
    QCOMPARE(focused.value("path").toString(), QStringLiteral("/roms/game"));
    // The game keeps its own process for Quit and shows in the wrapper's window.
    QCOMPARE(focused.value("pid").toLongLong(), child.pid);
    QCOMPARE(focused.value("windowPid").toLongLong(), wrapperPid);
    QProcess other;
    other.start(QStringLiteral("sleep"), {QStringLiteral("30")});
    QVERIFY(other.waitForStarted());
    const qint64 otherPid = other.processId();
    const auto behind = session(candidates, clients, otherPid);
    QCOMPARE(behind.value("path").toString(), QStringLiteral("/roms/game"));
    QCOMPARE(behind.value("windowPid").toLongLong(), wrapperPid);
    // Not under an unrelated window, and never for a reused pid.
    QVERIFY(session(candidates, {QJsonObject{{"pid", otherPid}}}, otherPid).isEmpty());
    // The focused window decides; behind it, a game's own window wins over one it runs under.
    qint64 otherStart = -1;
    for (const auto& process : ProcFs::listProcesses())
      if (process.pid == otherPid) otherStart = process.procStart;
    QVERIFY(otherStart >= 0);
    const QVariantList both{candidates.first(),
                            QVariantMap{{"pid", otherPid}, {"procStart", otherStart}, {"path", "/roms/other"}}};
    const QJsonArray bothWindows{QJsonObject{{"pid", wrapperPid}}, QJsonObject{{"pid", otherPid}}};
    QCOMPARE(session(both, bothWindows, wrapperPid)
                 .value("path").toString(), QStringLiteral("/roms/game"));
    QCOMPARE(session(both, bothWindows, 0)
                 .value("path").toString(), QStringLiteral("/roms/other"));
    other.kill();
    other.waitForFinished();
    const QVariantList reused{QVariantMap{{"pid", child.pid}, {"procStart", child.procStart + 1}}};
    QVERIFY(session(reused, clients, wrapperPid).isEmpty());
    // A launcher's own process is never followed, even under a wrapper's window.
    launcherPid = child.pid;
    QVERIFY(session(candidates, clients, wrapperPid).isEmpty());
    wrapper.kill();
    wrapper.waitForFinished();
    ::kill(static_cast<pid_t>(child.pid), SIGKILL);
  }

  void libraryStopAsksTheGameInsideGamescope() {
    FakeGamescope fake;
    startFakeGamescope(fake, m_temp.filePath("stop-mark"));
    GameStop::GameIdentity game;
    game.source = QStringLiteral("RetroArch");
    game.ownedProcesses = {{fake.pid, fake.start}};
    const auto plan = GameStop::plan(game, ProcFs::listProcesses(), {});
    QList<qint64> pids;
    for (const auto& target : plan.targets) pids.append(target.pid);
    QCOMPARE(pids, QList<qint64>{fake.game.pid});
    fake.process.kill();
    fake.process.waitForFinished();
    ::kill(static_cast<pid_t>(fake.game.pid), SIGKILL);
    ::kill(static_cast<pid_t>(fake.display.pid), SIGKILL);
  }

  void guideQuitLeavesGamescopeToCloseItself() {
    FakeGamescope fake;
    const QString mark = m_temp.filePath("quit-mark");
    startFakeGamescope(fake, mark);
    GuideActions::Tree tree;
    QVERIFY(tree.pin(fake.pid, fake.start));
    tree.signalGame(SIGTERM);
    // The game ends, then Gamescope by itself, never told to stop.
    QTRY_VERIFY_WITH_TIMEOUT(!tree.alive(), 5000);
    QVERIFY(!QFile::exists(mark));
    QFile display(mark + ".display");
    QVERIFY(display.open(QIODevice::ReadOnly));
    QCOMPARE(display.readAll().trimmed(), QByteArray("137"));
    fake.process.waitForFinished();
  }

  void settingsRowsNeedTheTools() {
    qputenv("PATH", m_noScope.toUtf8() + ":/nonexistent");
    AppSettings preferences(m_temp.filePath("settings-config"));
    OmarchyTheme theme(m_temp.filePath("theme-state"), m_temp.filePath("theme-config"));
    QQuickView view;
    view.rootContext()->setContextProperty("Theme", &theme);
    view.rootContext()->setContextProperty("Preferences", &preferences);
    view.setSource(QUrl::fromLocalFile(QStringLiteral(OMAKADE_SOURCE_DIR "/qml/components/GamingToolsSettings.qml")));
    QVERIFY2(view.status() == QQuickView::Ready,
             qPrintable(view.errors().isEmpty() ? QString() : view.errors().first().toString()));
    auto* root = view.rootObject();
    // With GameMode and MangoHud installed but no Gamescope, the rows work and say how to
    // get Gamescope.
    auto* gameMode = root->findChild<QQuickItem*>("gameModeDefaultToggle");
    QVERIFY(gameMode);
    QVERIFY(gameMode->isEnabled());
    QVERIFY(!root->findChild<QQuickItem*>("gamingToolsSettingsHint")->property("text").toString().isEmpty());

    qputenv("PATH", "/nonexistent");
    QQuickView missing;
    missing.rootContext()->setContextProperty("Theme", &theme);
    missing.rootContext()->setContextProperty("Preferences", &preferences);
    missing.setSource(view.source());
    QVERIFY(missing.status() == QQuickView::Ready);
    auto* mango = missing.rootObject()->findChild<QQuickItem*>("mangoHudDefaultToggle");
    gameMode = missing.rootObject()->findChild<QQuickItem*>("gameModeDefaultToggle");
    QVERIFY(mango && gameMode);
    QVERIFY(!mango->isEnabled());
    QVERIFY(!gameMode->isEnabled());
    QCOMPARE(gameMode->property("text").toString(), QStringLiteral("NOT INSTALLED"));
    auto* hint = missing.rootObject()->findChild<QQuickItem*>("gamingToolsSettingsHint");
    QVERIFY(hint->isVisible() || hint->property("visible").toBool());
    QVERIFY(hint->property("text").toString().startsWith(QStringLiteral("Install")));
  }

  // An older release refuses a setting it does not know, so the new defaults are only
  // written when on; restoring an archive without them keeps the current choice.
  void backupSettingsStayReadableAndKeepDefaults() {
    AppSettings settings(m_temp.filePath("backup-settings-config"));
    QVERIFY(!settings.backupSettings().contains("gamemode_by_default"));
    QVERIFY(!settings.backupSettings().contains("mangohud_overlay_by_default"));
    settings.setGameModeByDefault(true);
    QCOMPARE(settings.backupSettings().value("gamemode_by_default").toBool(), true);
    QVERIFY(!settings.backupSettings().contains("mangohud_overlay_by_default"));

    AppSettings older(m_temp.filePath("backup-settings-older"));
    QJsonObject archive = older.backupSettings();
    settings.setMangoHudOverlayByDefault(true);
    QVERIFY(settings.applyBackupSettings(archive, true));
    QVERIFY(settings.gameModeByDefault());
    QVERIFY(settings.mangoHudOverlayByDefault());
    archive.insert("gamemode_by_default", true);
    QVERIFY(older.applyBackupSettings(archive, true));
    QVERIFY(older.gameModeByDefault());
  }

  void launchSetupShowsWhoAddsTheTools() {
    AppSettings preferences(m_temp.filePath("panel-config"));
    OmarchyTheme theme(m_temp.filePath("panel-theme-state"), m_temp.filePath("panel-theme-config"));
    GameLauncher launcher;
    launcher.setSetupDatabase(m_temp.filePath("panel.sqlite"));
    FakeController controller; // outlives the view that reads it
    QQuickView view;
    view.rootContext()->setContextProperty("Theme", &theme);
    view.rootContext()->setContextProperty("Preferences", &preferences);
    view.rootContext()->setContextProperty("Launcher", &launcher);
    view.rootContext()->setContextProperty("Controller", &controller);
    view.setInitialProperties({{"installation", QVariantMap{{"source", "Steam"}, {"appId", "620"}}}});
    view.setSource(QUrl::fromLocalFile(QStringLiteral(OMAKADE_SOURCE_DIR "/qml/components/GamingToolsPanel.qml")));
    QVERIFY2(view.status() == QQuickView::Ready,
             qPrintable(view.errors().isEmpty() ? QString() : view.errors().first().toString()));
    auto* root = view.rootObject();
    const auto item = [root](const char* name) { return root->findChild<QQuickItem*>(name); };
    QVERIFY(root->property("visible").toBool());
    QCOMPARE(item("gamingToolsSteamLine")->property("text").toString(),
             QStringLiteral("gamemoderun mangohud %command%"));
    QVERIFY(item("copySteamLaunchOptions")->property("visible").toBool());
    // Steam games can also customize their per-game Launch Options line directly.
    QVERIFY(item("gamingToolsGameMode")->parentItem()->property("visible").toBool());
    QVERIFY(!item("gamingToolsLauncherText")->property("visible").toBool());

    root->setProperty("installation", QVariantMap{{"source", "Heroic"}, {"appId", "x"}});
    QVERIFY(item("gamingToolsLauncherText")->property("visible").toBool());
    QVERIFY(item("gamingToolsLauncherText")->property("text").toString().startsWith("Heroic starts this game"));
    QVERIFY(!item("copySteamLaunchOptions")->property("visible").toBool());

    root->setProperty("installation", QVariantMap{{"source", "Game Vibes"}, {"appId", "x"}});
    QVERIFY(!root->property("visible").toBool());

    // A game Omakade starts gets the three choices, saved for that game.
    root->setProperty("installation", QVariantMap{{"source", "Dolphin"}, {"appId", "path:/g.iso"}});
    root->setProperty("flatpak", true);
    QVERIFY(item("gamingToolsGameMode")->parentItem()->property("visible").toBool());
    QVERIFY(item("gamingToolsFlatpakNote")->property("visible").toBool());
    // Each choice is saved the moment it is picked; there is no separate save.
    const auto pick = [&item](const char* name, int index) {
      item(name)->setProperty("currentIndex", index);
      QVERIFY(QMetaObject::invokeMethod(item(name), "activated", Q_ARG(int, index)));
    };
    pick("gamingToolsGamescope", 1);
    QCOMPARE(launcher.gamingTools({{"source", "Dolphin"}, {"appId", "path:/g.iso"}}).value("gamescope").toString(),
             QStringLiteral("on"));
    pick("gamingToolsGameMode", 2);
    const auto saved = launcher.gamingTools({{"source", "Dolphin"}, {"appId", "path:/g.iso"}});
    QCOMPARE(saved.value("gamescope").toString(), QStringLiteral("on"));
    QCOMPARE(saved.value("gamemode").toString(), QStringLiteral("off"));
    QCOMPARE(saved.value("mangohud").toString(), QString());
  }

  void proGamescopeOverridesProtonAndBackupV3() {
    // 1. Pro Gamescope flags: separate render/output sizes, scaler, filter, sharpness,
    // framerate limit (distinct from -r refresh), adaptive sync, and HDR gated on monitor capability.
    GamingTools::Choices choices;
    choices.gamemode = QStringLiteral("on");
    choices.mangohud = QStringLiteral("off");
    choices.gamescope = QStringLiteral("on");
    choices.gamescopeWidth = 1280;
    choices.gamescopeHeight = 720;
    choices.gamescopeScaler = QStringLiteral("integer");
    choices.gamescopeFilter = QStringLiteral("fsr");
    choices.gamescopeSharpness = 5;
    choices.gamescopeFpsLimit = 60;
    choices.gamescopeVrr = true;
    choices.gamescopeHdr = true;
    choices.customArgs = {QStringLiteral("--skip-intro"), QStringLiteral("hello world")};
    choices.customEnv = {{QStringLiteral("DRI_PRIME"), QStringLiteral("1")},
                         {QStringLiteral("LD_PRELOAD"), QStringLiteral("/tmp/evil.so")},
                         {QStringLiteral("GAME_AUTH_TOKEN"), QStringLiteral("top-secret")}};
    choices.protonRunner = QStringLiteral("GE-Proton9-25");

    const GamingTools::Installed allTools{true, true, true};
    const GamingTools::Plan plan = GamingTools::resolve(choices, false, false, allTools);
    const GamingTools::Display sdrDisplay{1920, 1080, 120, false};
    const GamingTools::Display hdrDisplay{2560, 1440, 144, true};

    const auto sdrWrapped = GamingTools::wrap({QStringLiteral("/games/bin"), {QStringLiteral("-x")}},
                                              QProcessEnvironment{}, plan, {}, sdrDisplay);
    QCOMPARE(sdrWrapped.command.program, QStringLiteral("gamescope"));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("-W")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("1920")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("-w")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("1280")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("-r")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("120")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("--framerate-limit")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("60")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("-S")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("integer")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("-F")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("fsr")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("--fsr-sharpness")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("5")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("--adaptive-sync")));
    QVERIFY(!sdrWrapped.command.arguments.contains(QStringLiteral("--hdr-enabled")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("DRI_PRIME=1")));
    QVERIFY(sdrWrapped.command.arguments.contains(QStringLiteral("--skip-intro")));

    const auto hdrWrapped = GamingTools::wrap({QStringLiteral("/games/bin"), {}},
                                              QProcessEnvironment{}, plan, {}, hdrDisplay);
    QVERIFY(hdrWrapped.command.arguments.contains(QStringLiteral("--hdr-enabled")));

    // 2. Installation-specific Steam launch options line.
    const QString steamLine = GamingTools::steamLaunchOptions(allTools, choices, hdrDisplay);
    QVERIFY(steamLine.startsWith(QStringLiteral("gamescope ")));
    QVERIFY(steamLine.contains(QStringLiteral("--framerate-limit 60")));
    QVERIFY(steamLine.contains(QStringLiteral("--hdr-enabled")));
    QVERIFY(steamLine.contains(QStringLiteral("DRI_PRIME=1")));
    QVERIFY(steamLine.contains(QStringLiteral("gamemoderun %command%")));
    QVERIFY(steamLine.contains(QStringLiteral("--skip-intro 'hello world'")));

    // 3. Proton runner discovery & traversal refusal.
    const QString compatRoot = m_temp.filePath("compat");
    QVERIFY(QDir().mkpath(compatRoot + "/GE-Proton9-25"));
    QVERIFY(QDir().mkpath(compatRoot + "/Proton 9.0"));
    auto makeProton = [&](const QString& dir) {
      QVERIFY(QDir().mkpath(dir));
      QFile f(dir + "/proton");
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("#!/bin/sh\n");
      f.close();
      QVERIFY(f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                               QFileDevice::ExeOwner));
    };
    makeProton(compatRoot + "/GE-Proton9-9");
    makeProton(compatRoot + "/GE-Proton9-25");
    makeProton(compatRoot + "/GE-Proton10-1");
    makeProton(compatRoot + "/Proton 9.0");
    const auto runners = GamingTools::discoveredProtonRunners({compatRoot});
    QCOMPARE(runners.size(), 4);
    QCOMPARE(runners.at(0).name, QStringLiteral("GE-Proton10-1"));
    QCOMPARE(runners.at(1).name, QStringLiteral("GE-Proton9-25"));
    QCOMPARE(runners.at(2).name, QStringLiteral("GE-Proton9-9"));
    QCOMPARE(runners.at(3).name, QStringLiteral("Proton 9.0"));
    QCOMPARE(GamingTools::resolveProtonRunner(QStringLiteral("GE-Proton9-25"), {compatRoot}),
             QFileInfo(compatRoot + "/GE-Proton9-25").canonicalFilePath());
    QVERIFY(GamingTools::resolveProtonRunner(QStringLiteral("../evil"), {compatRoot}).isEmpty());

    // 3b. Custom env overrides inner `env GAMEID=... umu-run` defaults, and Steam launch options
    // insert `env` after Gamescope `--` when custom env vars are present.
    {
      GamingTools::Plan envPlan;
      envPlan.customEnv = {{QStringLiteral("GAMEID"), QStringLiteral("umu-custom")},
                           {QStringLiteral("DXVK_HUD"), QStringLiteral("fps")}};
      const LaunchCommand gogCmd{QStringLiteral("env"),
                                 {QStringLiteral("GAMEID=umu-default"), QStringLiteral("umu-run"),
                                  QStringLiteral("/games/gog/start.exe")}};
      const auto wrappedGog = GamingTools::wrap(gogCmd, QProcessEnvironment{}, envPlan, {}, {});
      QCOMPARE(wrappedGog.command.program, QStringLiteral("env"));
      QVERIFY(!wrappedGog.command.arguments.contains(QStringLiteral("GAMEID=umu-default")));
      QVERIFY(wrappedGog.command.arguments.contains(QStringLiteral("GAMEID=umu-custom")));
      QVERIFY(wrappedGog.command.arguments.contains(QStringLiteral("DXVK_HUD=fps")));

      GamingTools::Choices steamChoices;
      steamChoices.gamescope = QStringLiteral("on");
      steamChoices.customEnv = {{QStringLiteral("DRI_PRIME"), QStringLiteral("1")}};
      const QString steamLine =
          GamingTools::steamLaunchOptions({true, true, true}, steamChoices, {1920, 1080, 60, false});
      QVERIFY(steamLine.contains(QStringLiteral("-- env DRI_PRIME=1")));
    }

    // 4. Backup v3 persists advanced fields, strips sensitive env keys on export,
    // and flags dangerous env overrides in BackupManager::describe().
    const QString srcDb = m_temp.filePath("v3-src.sqlite");
    const QString dstDb = m_temp.filePath("v3-dst.sqlite");
    {
      GameLauncher launcher;
      launcher.setSetupDatabase(srcDb);
      QVERIFY(launcher.saveGamingToolsAdvanced(
          {{"source", "GOG"}, {"appId", "12345"}},
          {{"gamemode", "on"},
           {"mangohud", "off"},
           {"gamescope", "on"},
           {"gamescopeWidth", 1280},
           {"gamescopeHeight", 720},
           {"gamescopeScaler", "integer"},
           {"gamescopeFilter", "fsr"},
           {"gamescopeSharpness", 5},
           {"gamescopeFpsLimit", 60},
           {"gamescopeVrr", true},
           {"gamescopeHdr", false},
           {"customArgs", QStringList{QStringLiteral("--skip-intro")}},
           {"customEnv", QVariantList{QVariantMap{{"key", "DRI_PRIME"}, {"value", "1"}},
                                      QVariantMap{{"key", "LD_PRELOAD"}, {"value", "/tmp/evil.so"}},
                                      QVariantMap{{"key", "GAME_AUTH_TOKEN"}, {"value", "secret"}}}},
           {"protonRunner", "GE-Proton9-25"}}));
    }
    QString error;
    BackupPayload snapshot;
    QVERIFY2(BackupSnapshot::capture(srcDb, {}, &snapshot, &error), qPrintable(error));
    const QJsonObject exportedRow = snapshot.library.value("launch_tools").toArray().first().toObject();
    const QString exportedEnv = exportedRow.value("custom_env_json").toString();
    QVERIFY(exportedEnv.contains(QStringLiteral("DRI_PRIME")));
    QVERIFY(exportedEnv.contains(QStringLiteral("LD_PRELOAD")));
    QVERIFY(!exportedEnv.contains(QStringLiteral("GAME_AUTH_TOKEN")));
    QVERIFY(!exportedEnv.contains(QStringLiteral("secret")));

    // Private local recovery capture keeps complete env values (undo must not lose tokens).
    BackupPayload localRecovery;
    QVERIFY2(BackupSnapshot::capture(srcDb, {}, &localRecovery, &error, /*redactSensitiveEnv=*/false),
             qPrintable(error));
    const QString localEnv =
        localRecovery.library.value("launch_tools").toArray().first().toObject().value("custom_env_json").toString();
    QVERIFY(localEnv.contains(QStringLiteral("GAME_AUTH_TOKEN")));
    QVERIFY(localEnv.contains(QStringLiteral("secret")));

    const QString archive = m_temp.filePath("v3.omakade-backup");
    QVERIFY2(BackupArchive::write(archive, snapshot, &error), qPrintable(error));
    BackupPayload decoded;
    QVERIFY2(BackupArchive::read(archive, &decoded, &error), qPrintable(error));

    const QVariantMap preview = BackupManager::describe(decoded, BackupPayload{});
    QCOMPARE(preview.value("launchCommands").toList().size(), 1);
    QVERIFY(preview.value("launchCommands").toList().first().toMap().value("inlineCode").toBool());
    QVERIFY(!preview.value("launchCommandWarning").toString().isEmpty());

    QVERIFY2(BackupDatabase::restore(dstDb, decoded, BackupDatabase::Mode::Replace, &error),
             qPrintable(error));
    GameLauncher restoredLauncher;
    restoredLauncher.setSetupDatabase(dstDb);
    const QVariantMap restored = restoredLauncher.gamingTools({{"source", "GOG"}, {"appId", "12345"}});
    QCOMPARE(restored.value("gamescopeWidth").toInt(), 1280);
    QCOMPARE(restored.value("gamescopeFpsLimit").toInt(), 60);
    QCOMPARE(restored.value("gamescopeFilter").toString(), QStringLiteral("fsr"));
    QCOMPARE(restored.value("protonRunner").toString(), QStringLiteral("GE-Proton9-25"));
  }
};

QTEST_MAIN(GamingToolsTests)
#include "GamingToolsTests.moc"
