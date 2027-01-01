#include "guide/GuideClient.h"
#include "guide/GuidePayload.h"
#include "guide/ResidentGuide.h"
#include "tracking/SessionDatabase.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLocalSocket>
#include <QLocalServer>
#include "guide/GuideEnvironment.h"
#include <fcntl.h>
#include <linux/input.h>
#include <QSqlQuery>
#include <sys/stat.h>
#include <unistd.h>
#include <QScopeGuard>
#include <time.h>

class ResidentGuideTests final : public QObject {
  Q_OBJECT
private slots:
  void residentOwnsShortcutWithoutGui();
  void retryWaitsForNewSocket();
  void missingServiceHomeFallback();
  void recordingFailureKeepsGuide();
  void upgradeAndMergedRequests();
  void enablesServiceOnce();
  void enablesServiceOffOmarchy();
  void startsRecorderOffOmarchy();
  void reconnectRefreshesEnvironment();
  void preparingDeadlineOwnsDecision();
  void failedProvisionRetries();
  void justStartedResidentIsNotRestarted();
  void staleResidentIsRestarted();
  void restartsMismatchedDaemonVersion();
  void shortcutRestartsReplacedDaemon();
  void ambiguousEnvironmentIsUnavailable();
  void gameLaunchCancelsRescan();
  void parkedGameOutOfViewKeepsResume();
  void prefixSessionFindsXodusGame();
  void resolvesHeroicDirectoryHandoffAndRetroArchIds();
  void directGogGameFindsItsModes();
  void epicGameStartedOutsideOmakadeShowsAchievements();
  void steamAskSaveNoteHistoryAndGuideOnly();
};

void ResidentGuideTests::residentOwnsShortcutWithoutGui() {
  QTemporaryDir root; QVERIFY(root.isValid());
  const auto bin = root.path() + "/bin", runtime = root.path() + "/runtime", config = root.path() + "/config", data = root.path() + "/data";
  for (const auto& path : {bin, runtime, config + "/omarchy/plugins/omakade.guide", data + "/omakade"}) QVERIFY(QDir().mkpath(path));
  ::chmod(QFile::encodeName(runtime).constData(), 0700);
  const auto write = [](const QString& path, const QByteArray& contents, bool executable = false) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(contents) != contents.size()) return false; file.close();
    return !executable || QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  };
  QVERIFY(write(config + "/omarchy/plugins/omakade.guide/manifest.json", "{}"));
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  QProcess game; game.start("sleep", {"30"}); QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId())); QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll(); const auto start = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();
  const auto databasePath = data + "/omakade/library.sqlite3";
  QSqlDatabase database; QVERIFY(SessionDatabase::open(database, databasePath, "resident-test"));
  QVERIFY(SessionDatabase::beginSession(database, "/games/test.rom", "Dolphin", QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
  database.close(); database = {}; QSqlDatabase::removeDatabase("resident-test");
  const auto active = QJsonDocument(QJsonObject{{"pid", game.processId()}, {"address", "0x123"}, {"fullscreen", 1}}).toJson(QJsonDocument::Compact);
  const auto clients = QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x123"}, {"monitor", 0}}}).toJson(QJsonDocument::Compact);
  const auto queryLog = root.path() + "/queries";
  QVERIFY(write(bin + "/systemctl", "#!/bin/sh\n[ \"$2\" = show-environment ] || exit 1\necho HYPRLAND_INSTANCE_SIGNATURE=late-test\necho WAYLAND_DISPLAY=wayland-test\n", true));
  QVERIFY(write(bin + "/hyprctl", "#!/bin/sh\n[ \"$HYPRLAND_INSTANCE_SIGNATURE\" = late-test ] || exit 1\necho \"$@\" >> '" + queryLog.toUtf8() + "'\nif [ \"$1\" = eval ]; then echo ok; exit; fi\ncase \"$2\" in\nactivewindow) echo '" + active + "';;\nclients) echo '" + clients + "';;\nmonitors) echo '[{\"id\":0,\"name\":\"TEST-1\"}]';;\neval) echo ok;;\nesac\n", true));
  const auto summonFile = root.path() + "/summon.json", shellLog = root.path() + "/shell.log";
  const auto slowSummon = root.path() + "/slow-summon";
  QVERIFY(write(bin + "/omarchy-shell", QString(R"(#!/bin/sh
if [ "$2" = summon ]; then
  {
    [ ! -e '%3' ] || sleep 0.1
    printf '%s\n' "$4"
  } > '%1.tmp' || exit 1
  mv '%1.tmp' '%1' || exit 1
fi
printf '%s %s %s\n' "$1" "$2" "$3" >> '%2'
echo ok
)").arg(summonFile, shellLog, slowSummon).toUtf8(), true));
  auto env = QProcessEnvironment::systemEnvironment();
  env.remove("HYPRLAND_INSTANCE_SIGNATURE"); env.remove("WAYLAND_DISPLAY");
  env.insert("PATH", bin + ':' + env.value("PATH")); env.insert("XDG_RUNTIME_DIR", runtime); env.insert("TMPDIR", runtime);
  env.insert("XDG_CONFIG_HOME", config); env.insert("XDG_DATA_HOME", data); env.insert("XDG_STATE_HOME", root.path() + "/state");
  env.insert("XDG_CACHE_HOME", root.path() + "/cache");
  // Any accidental QGuiApplication path fails. The shortcut must use Qt Core alone.
  env.insert("QT_QPA_PLATFORM", "invalid-platform-for-resident-test");
  env.insert("QT_FORCE_STDERR_LOGGING", "1");
  QProcess daemon; daemon.setProcessEnvironment(env); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only", "--guide-input-test"});
  QVERIFY(daemon.waitForStarted());
  const auto cleanup = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  // An early default.target service acquires its desktop environment after login.
  QVERIFY(QDir().mkpath(runtime + "/hypr/late-test"));
  QVERIFY(write(runtime + "/hypr/late-test/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-test\n"));
  QVERIFY(write(runtime + "/wayland-test", ""));
  QLocalServer events; QVERIFY(events.listen(runtime + "/hypr/late-test/.socket2.sock"));
  QPointer<QLocalSocket> eventPeer;
  connect(&events, &QLocalServer::newConnection, &events, [&] {
    while (auto* peer = events.nextPendingConnection()) eventPeer = peer;
  });
  // Environment discovery may first make a short reachability probe.
  QTRY_VERIFY(eventPeer && eventPeer->state() == QLocalSocket::ConnectedState);
  QTRY_VERIFY(!events.hasPendingConnections());
  QTest::qWait(50);
  QTRY_VERIFY(eventPeer && eventPeer->state() == QLocalSocket::ConnectedState);
  QTRY_VERIFY(QFileInfo::exists(runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid())));
  // A second daemon must fail before either guide socket is removed.
  QProcess second; second.setProcessEnvironment(env); second.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(second.waitForFinished()); QCOMPARE(second.exitCode(), 1);
  const auto marker = root.path() + "/state/omakade/guide-plugin-enabled";
  QVERIFY(!QFileInfo::exists(marker));
  QProcess shortcut; shortcut.setProcessEnvironment(env);
  shortcut.start(QStringLiteral(OMAKADE_APP), {"--game-mode-toggle"});
  QVERIFY(shortcut.waitForFinished(5000));
  QCOMPARE(shortcut.exitCode(), 0);
  QVERIFY2(!shortcut.readAllStandardError().contains("platform plugin"), "Shortcut initialized Qt GUI");
  QTRY_VERIFY(QFileInfo::exists(summonFile));
  QFile summon(summonFile); QVERIFY(summon.open(QIODevice::ReadOnly));
  const auto payload = QJsonDocument::fromJson(summon.readAll()).object();
  QCOMPARE(payload.value("output").toString(), "TEST-1");
  QCOMPARE(payload.value("version").toInt(), GuidePayload::kVersion);
  QCOMPARE(payload.value("data").toObject().value("game").toObject().value("source").toString(), "Dolphin");
  const auto backend = payload.value("backend").toObject();
  QLocalSocket plugin; plugin.connectToServer(backend.value("socket").toString()); QVERIFY(plugin.waitForConnected());
  const auto send = [&](const QString& action) {
    plugin.write(QJsonDocument(QJsonObject{{"version", GuidePayload::kVersion}, {"token", backend.value("token")}, {"action", action}}).toJson(QJsonDocument::Compact) + '\n');
    QVERIFY(plugin.waitForBytesWritten());
  };
  send("opened");
  QTest::qWait(30);
  plugin.readAll();
  plugin.write(QJsonDocument(QJsonObject{{"version", GuidePayload::kVersion}, {"token", backend.value("token")},
    {"action", "inject"}, {"value", QJsonObject{{"type", 1}, {"code", 0x221}, {"value", 1}}}}).toJson(QJsonDocument::Compact) + '\n');
  QVERIFY(plugin.waitForBytesWritten());
  QByteArray inputMessages;
  QTRY_VERIFY(([&] { inputMessages += plugin.readAll(); return inputMessages.contains("\"type\":\"input\""); })());
  // Family changes and input share a socket so a late shell update cannot reset
  // the cursor after navigation has already arrived.
  QVERIFY(inputMessages.indexOf("\"type\":\"update\"") >= 0);
  QVERIFY(inputMessages.indexOf("\"type\":\"update\"") < inputMessages.indexOf("\"type\":\"input\""));
  shortcut.start(QStringLiteral(OMAKADE_APP), {"--guide-toggle"}); QVERIFY(shortcut.waitForFinished(5000)); QCOMPARE(shortcut.exitCode(), 0);
  QTRY_VERIFY(([&] { QFile log(shellLog); return log.open(QIODevice::ReadOnly) && log.readAll().contains("shell hide omakade.guide"); })());
  QFile log(shellLog); QVERIFY(log.open(QIODevice::ReadOnly));
  QTRY_VERIFY(([&] { QFile queries(queryLog); return queries.open(QIODevice::ReadOnly) && queries.readAll().contains("hl.dispatch(hl.dsp.focus({window=\"address:0x123\"}))"); })());
  const auto shellCalls = log.readAll(); QVERIFY(!shellCalls.contains("rescanPlugins")); QVERIFY(!shellCalls.contains("call omakade.guide update"));
  const auto control = [&](const QString& action, QJsonObject data = {}) {
    data.insert("action", action);
    QLocalSocket socket; socket.connectToServer(runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid()));
    if (!socket.waitForConnected()) return QJsonObject{};
    socket.write(QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n');
    if (!socket.waitForReadyRead()) return QJsonObject{};
    return QJsonDocument::fromJson(socket.readAll()).object();
  };
  // Clock-only publisher changes must not turn the library's one-second updates
  // back into compositor process spawning.
  QJsonObject published{{"pid", game.processId()}, {"procStart", start}, {"source", "Dolphin"}, {"path", "/games/test.rom"}, {"elapsedSeconds", 1}};
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}}).value("result").toString(), "handled");
  QTest::qWait(100);
  QFile publishedQueries(queryLog); QVERIFY(publishedQueries.open(QIODevice::ReadOnly)); const auto publishCalls = publishedQueries.readAll().count('\n'); publishedQueries.close();
  for (int second = 2; second < 5; ++second) {
    published.insert("elapsedSeconds", second);
    control("publish", {{"sessions", QJsonArray{published}}}); QTest::qWait(40);
  }
  QVERIFY(publishedQueries.open(QIODevice::ReadOnly)); QCOMPARE(publishedQueries.readAll().count('\n'), publishCalls);
  control("publish", {{"sessions", QJsonArray{}}});
  // Publish a game immediately after a cached no-game snapshot. A cache miss must
  // reconcile asynchronously, rather than routing this live game into the library.
  QVERIFY(SessionDatabase::open(database, databasePath, "resident-test-miss"));
  { QSqlQuery clear(database); QVERIFY(clear.exec("UPDATE play_sessions SET ended_at = 1")); }
  eventPeer->write("closewindow>>0x123\n"); eventPeer->flush();
  QTRY_VERIFY(!control("status").value("hasGame").toBool());
  QTRY_VERIFY(QFileInfo::exists(marker));
  QTest::qWait(100);
  QFile queries(queryLog); QVERIFY(queries.open(QIODevice::ReadOnly)); const auto idleCalls = queries.readAll().count('\n'); queries.close();
  QTest::qWait(1100);
  QVERIFY(queries.open(QIODevice::ReadOnly)); QCOMPARE(queries.readAll().count('\n'), idleCalls);
  // With no game, a controller's Home does what Start does in Omakade, while the keyboard
  // shortcut and the 1.15 setting keep the configured Game Mode toggle.
  QCOMPARE(control("shortcut", {{"node", "event29"}}).value("result").toString(), "fullscreen");
  QCOMPARE(control("shortcut").value("result").toString(), "fallback");
  QVERIFY(QDir().mkpath(config + "/omakade"));
  QVERIFY(write(config + "/omakade/config.toml", "home_button_opens_guide = false\n"));
  QCOMPARE(control("shortcut", {{"node", "event29"}}).value("result").toString(), "fallback");
  QVERIFY(QFile::remove(config + "/omakade/config.toml"));
  QVERIFY(SessionDatabase::beginSession(database, "/games/new.rom", "Dolphin", QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
  database.close(); database = {}; QSqlDatabase::removeDatabase("resident-test-miss");
  shortcut.start(QStringLiteral(OMAKADE_APP), {"--game-mode-toggle"});
  QVERIFY(shortcut.waitForFinished(5000)); QCOMPARE(shortcut.exitCode(), 0);
  QTRY_VERIFY(([&] { QFile events(shellLog); return events.open(QIODevice::ReadOnly) && events.readAll().count("shell summon omakade.guide") == 2; })());
  QFile secondSummon(summonFile); QVERIFY(secondSummon.open(QIODevice::ReadOnly));
  const auto secondBackend = QJsonDocument::fromJson(secondSummon.readAll()).object().value("backend").toObject();
  QLocalSocket secondPlugin; secondPlugin.connectToServer(secondBackend.value("socket").toString()); QVERIFY(secondPlugin.waitForConnected());
  secondPlugin.write(QJsonDocument(QJsonObject{{"version", 1}, {"token", secondBackend.value("token")}, {"action", "opened"}}).toJson(QJsonDocument::Compact) + '\n');
  QVERIFY(secondPlugin.waitForBytesWritten());
  const auto stopped = [&] {
    QFile state(QStringLiteral("/proc/%1/stat").arg(game.processId()));
    if (!state.open(QIODevice::ReadOnly)) return false;
    const auto raw = state.readAll(); return raw.mid(raw.lastIndexOf(')') + 2).startsWith('T');
  };
  QTRY_VERIFY(stopped());
  QCOMPARE(control("close").value("result").toString(), "handled");
  QTRY_VERIFY(!stopped());
  // A disabled plugin returns Home to its 1.15 Game Mode behavior.
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[]})"));
  QCOMPARE(control("shortcut").value("result").toString(), "fallback");
  // So does a parked Game Mode session, so Home resumes it exactly as before.
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", QJsonObject{{"gameModeParked", true}}}}).value("result").toString(), "handled");
  QCOMPARE(control("shortcut").value("result").toString(), "fallback");
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", QJsonObject{{"gameModeParked", false}}}}).value("result").toString(), "handled");
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  // Desktop from the guide parks Game Mode; the next Home resumes it and comes back to the
  // game with the guide open, not to the library or a 1.15 toggle.
  const auto summons = [&] { QFile calls(shellLog); return calls.open(QIODevice::ReadOnly) ? int(calls.readAll().count("shell summon omakade.guide")) : -1; };
  const auto queried = [&](const QByteArray& text) { QFile calls(queryLog); return calls.open(QIODevice::ReadOnly) && calls.readAll().contains(text); };
  const auto inGameMode = QJsonObject{{"gameModeActive", true}, {"gameModeParked", false}};
  const auto parkedContext = QJsonObject{{"gameModeActive", false}, {"gameModeParked", true}};
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", inGameMode}}).value("result").toString(), "handled");
  QCOMPARE(control("shortcut").value("result").toString(), "handled");
  QTRY_COMPARE(summons(), 3);
  {
    QFile desktopSummon(summonFile); QVERIFY(desktopSummon.open(QIODevice::ReadOnly));
    const auto desktopBackend = QJsonDocument::fromJson(desktopSummon.readAll()).object().value("backend").toObject();
    QLocalSocket desktopPlugin; desktopPlugin.connectToServer(desktopBackend.value("socket").toString()); QVERIFY(desktopPlugin.waitForConnected());
    for (const auto* action : {"opened", "desktop"}) {
      desktopPlugin.write(QJsonDocument(QJsonObject{{"version", GuidePayload::kVersion}, {"token", desktopBackend.value("token")}, {"action", action}}).toJson(QJsonDocument::Compact) + '\n');
      QVERIFY(desktopPlugin.waitForBytesWritten()); QTest::qWait(30);
    }
  }
  QTRY_VERIFY(queried("--game-mode-desktop"));
  QTRY_VERIFY(!stopped()); // Game Mode parks a running game, as when Home is held.
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", parkedContext}}).value("result").toString(), "handled");
  QCOMPARE(control("shortcut", {{"node", "event29"}}).value("result").toString(), "handled");
  QTRY_VERIFY(queried("--game-mode-return"));
  QCOMPARE(summons(), 3);
  // The library's title wins over the name the recorder made from the game's path.
  auto titled = published; titled.insert("metadata", QJsonObject{{"title", "Test Game"}});
  QCOMPARE(control("publish", {{"sessions", QJsonArray{titled}}, {"context", inGameMode}}).value("result").toString(), "handled");
  QTRY_COMPARE(summons(), 4);
  {
    QFile returnSummon(summonFile); QVERIFY(returnSummon.open(QIODevice::ReadOnly));
    QCOMPARE(QJsonDocument::fromJson(returnSummon.readAll()).object().value("data").toObject().value("game").toObject().value("title").toString(), "Test Game");
  }
  QTRY_VERIFY(stopped());
  QCOMPARE(control("close").value("result").toString(), "handled");
  QTRY_VERIFY(!stopped());
  // Back in Game Mode, a later park is not the guide's: Home resumes it the 1.15 way.
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", parkedContext}}).value("result").toString(), "handled");
  QCOMPARE(control("shortcut").value("result").toString(), "fallback");
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", inGameMode}}).value("result").toString(), "handled");
  // Force a scheduling gap while the next payload is being written. Observing
  // the summon log must imply that its complete payload has been published.
  QVERIFY(write(slowSummon, ""));
  shortcut.start(QStringLiteral(OMAKADE_APP), {"--game-mode-toggle"}); QVERIFY(shortcut.waitForFinished(5000)); QCOMPARE(shortcut.exitCode(), 0);
  QTRY_VERIFY(([&] { QFile calls(shellLog); return calls.open(QIODevice::ReadOnly) && calls.readAll().count("shell summon omakade.guide") == 5; })());
  QFile thirdSummon(summonFile); QVERIFY(thirdSummon.open(QIODevice::ReadOnly));
  QJsonParseError payloadError;
  const auto thirdPayload = QJsonDocument::fromJson(thirdSummon.readAll(), &payloadError).object();
  QCOMPARE(payloadError.error, QJsonParseError::NoError);
  const auto thirdBackend = thirdPayload.value("backend").toObject();
  QCOMPARE(thirdBackend.value("socket"), backend.value("socket"));
  QVERIFY(!thirdBackend.value("token").toString().isEmpty());
  QVERIFY(thirdBackend.value("token") != secondBackend.value("token"));
  QLocalSocket thirdPlugin; thirdPlugin.connectToServer(thirdBackend.value("socket").toString()); QVERIFY(thirdPlugin.waitForConnected());
  thirdPlugin.write(QJsonDocument(QJsonObject{{"version", 1}, {"token", thirdBackend.value("token")}, {"action", "opened"}}).toJson(QJsonDocument::Compact) + '\n');
  QVERIFY(thirdPlugin.waitForBytesWritten()); QTest::qWait(30);
  QCOMPARE(control("close").value("result").toString(), "handled");
  // A controller's Home opens the guide over the game even while Game Mode is parked,
  // where the keyboard shortcut resumes the session.
  QCOMPARE(control("publish", {{"sessions", QJsonArray{published}}, {"context", parkedContext}}).value("result").toString(), "handled");
  QCOMPARE(control("shortcut").value("result").toString(), "fallback");
  QCOMPARE(control("shortcut", {{"node", "event29"}}).value("result").toString(), "handled");
  QTRY_COMPARE(summons(), 6);
  QCOMPARE(control("close").value("result").toString(), "handled");
  QByteArray messages;
  QTRY_VERIFY2(([&] {
    messages += daemon.readAllStandardError();
    return messages.contains("summon dispatched") && messages.contains("opened elapsed_ms=") && messages.contains("closed elapsed_ms=");
  })(), qPrintable(QString::fromUtf8(messages + daemon.readAllStandardOutput())));
  // A missing resident endpoint routes the shortcut to the 1.15 library command.
  daemon.kill(); QVERIFY(daemon.waitForFinished());
  QLocalServer library; QVERIFY(library.listen(runtime + QStringLiteral("/omakade-%1").arg(::getuid())));
  env.insert("QT_QPA_PLATFORM", "offscreen"); shortcut.setProcessEnvironment(env);
  shortcut.start(QStringLiteral(OMAKADE_APP), {"--game-mode-toggle"});
  QVERIFY(shortcut.waitForFinished(5000)); QCOMPARE(shortcut.exitCode(), 0);
  QTRY_VERIFY(library.hasPendingConnections()); auto* peer = library.nextPendingConnection();
  QTRY_VERIFY(peer->bytesAvailable() > 0); QCOMPARE(peer->readAll(), QByteArray("game-mode toggle game-mode-fallback"));

}

namespace {
bool writeTestFile(const QString& path, const QByteArray& data, bool executable = false) {
  QFile file(path); if (!file.open(QIODevice::WriteOnly)) return false;
  file.write(data); file.close();
  return !executable || QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}
struct Fixture {
  QTemporaryDir root;
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  QString runtime, bin, config, data;
  QLocalServer events;
  Fixture() {
    runtime = root.filePath("runtime"); bin = root.filePath("bin"); config = root.filePath("config"); data = root.filePath("data");
    for (const auto& path : {runtime, bin, config + "/omarchy/plugins/omakade.guide", data + "/omakade"}) QDir().mkpath(path);
    ::chmod(QFile::encodeName(runtime).constData(), 0700);
    environment.insert("XDG_RUNTIME_DIR", runtime); environment.insert("TMPDIR", runtime);
    environment.insert("QT_FORCE_STDERR_LOGGING", "1"); environment.insert("XDG_CONFIG_HOME", config);
    environment.insert("XDG_DATA_HOME", data); environment.insert("XDG_STATE_HOME", root.filePath("state"));
    environment.insert("XDG_CACHE_HOME", root.filePath("cache"));
    environment.insert("PATH", bin + ':' + environment.value("PATH"));
    environment.insert("HYPRLAND_INSTANCE_SIGNATURE", "test"); environment.insert("WAYLAND_DISPLAY", "test");
    QDir().mkpath(runtime + "/hypr/test");
    writeTestFile(runtime + "/hypr/test/hyprland.lock", QByteArray::number(::getpid()) + "\ntest\n");
    writeTestFile(runtime + "/test", "");
    events.listen(runtime + "/hypr/test/.socket2.sock");
    writeTestFile(config + "/omarchy/plugins/omakade.guide/manifest.json", "{}");
    writeTestFile(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})");
    writeTestFile(bin + "/systemctl", "#!/bin/sh\nexit 1\n", true);
    writeTestFile(bin + "/hyprctl", "#!/bin/sh\necho '[]'\n", true);
    writeTestFile(bin + "/omarchy-shell", "#!/bin/sh\necho ok\n", true);
  }
  QString endpoint() const { return runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid()); }
};
}

void ResidentGuideTests::retryWaitsForNewSocket() {
  Fixture fixture;
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); });
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\nexit 0\n", true));
  QLocalServer server;
  connect(&server, &QLocalServer::newConnection, &server, [&] {
    auto* peer = server.nextPendingConnection();
    connect(peer, &QLocalSocket::readyRead, peer, [peer] {
      peer->readAll(); peer->write("{\"result\":\"handled\"}\n"); peer->flush();
    });
  });
  // A successful systemctl start precedes the daemon opening its socket.
  QTimer::singleShot(350, &server, [&] { QVERIFY(server.listen(fixture.endpoint())); });
  QString result; QElapsedTimer elapsed; elapsed.start();
  GuideClient::requestShortcut({}, this, [&](const QString& reply, const QJsonObject&) { result = reply; });
  QTRY_COMPARE(result, QString("handled")); QVERIFY(elapsed.elapsed() >= 350); QVERIFY(elapsed.elapsed() < 2500);
}

void ResidentGuideTests::missingServiceHomeFallback() {
  Fixture fixture;
  const auto log = fixture.root.filePath("home-fallback");
  QVERIFY(writeTestFile(fixture.bin + "/hyprctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\necho ok\n", true));
  const auto dev = fixture.root.filePath("dev"), sys = fixture.root.filePath("sys/event0/device");
  QVERIFY(QDir().mkpath(dev)); QVERIFY(QDir().mkpath(sys + "/capabilities"));
  QVERIFY(writeTestFile(sys + "/name", "Microsoft X-Box 360 pad\n"));
  QVERIFY(writeTestFile(sys + "/capabilities/key", "7cdb000000000000 0 0 0 0\n"));
  QVERIFY(writeTestFile(sys + "/capabilities/abs", "3003f\n"));
  const auto node = dev + "/event0"; QCOMPARE(::mkfifo(QFile::encodeName(node).constData(), 0600), 0);
  const int writer = ::open(QFile::encodeName(node).constData(), O_RDWR | O_NONBLOCK); QVERIFY(writer >= 0);
  const auto cleanupNode = qScopeGuard([&] { ::close(writer); });
  QProcess button; button.setProcessEnvironment(fixture.environment);
  button.start(QStringLiteral(OMAKADE_GUIDE_BUTTON), {"--dev-dir", dev, "--sys-dir", fixture.root.filePath("sys"), "--hid-dev-dir", dev, "--hid-sys-dir", fixture.root.filePath("sys"), "--command", "omakade --game-mode-toggle"});
  QVERIFY(button.waitForStarted());
  const auto cleanup = qScopeGuard([&] { button.kill(); button.waitForFinished(); });
  QTest::qWait(1200); QCOMPARE(button.state(), QProcess::Running);
  for (int value : {1, 0, 1, 0}) {
    input_event event{}; event.type = EV_KEY; event.code = BTN_MODE; event.value = value;
    QCOMPARE(::write(writer, &event, sizeof(event)), ssize_t(sizeof(event)));
    QTest::qWait(30);
  }
  QTRY_VERIFY_WITH_TIMEOUT(([&] { QFile output(log); return output.open(QIODevice::ReadOnly) && output.readAll().contains("--game-mode-fallback --guide-device"); })(), 5000);
  QTest::qWait(500);
  QFile fallbackLog(log); QVERIFY(fallbackLog.open(QIODevice::ReadOnly)); QCOMPARE(fallbackLog.readAll().count("--game-mode-fallback --guide-device"), 1);
  QFile unit(QStringLiteral(OMAKADE_SOURCE_DIR "/packaging/omakade-guide-button.service.in")); QVERIFY(unit.open(QIODevice::ReadOnly));
  const auto text = unit.readAll(); QVERIFY(text.contains("Wants=omakade-sessiond.service")); QVERIFY(!text.contains("Requires="));
}

void ResidentGuideTests::recordingFailureKeepsGuide() {
  Fixture fixture;
  QVERIFY(writeTestFile(fixture.data + "/omakade/library.sqlite3", "not a database"));
  QProcess daemon; daemon.setProcessEnvironment(fixture.environment); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {});
  QVERIFY(daemon.waitForStarted());
  const auto cleanup = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  QTRY_VERIFY(QFileInfo::exists(fixture.endpoint()));
  QLocalSocket peer; peer.connectToServer(fixture.endpoint()); QVERIFY(peer.waitForConnected());
  peer.write("{\"action\":\"status\"}\n"); peer.flush(); QVERIFY(peer.waitForReadyRead());
  QCOMPARE(QJsonDocument::fromJson(peer.readAll()).object().value("result").toString(), "handled");
  QTest::qWait(100); QCOMPARE(daemon.state(), QProcess::Running);
  QByteArray diagnostic;
  QTRY_VERIFY(([&] { diagnostic += daemon.readAllStandardError(); return diagnostic.contains("could not open the play session database"); })());
}


void ResidentGuideTests::upgradeAndMergedRequests() {
  Fixture fixture;
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH"), oldConfig = qgetenv("XDG_CONFIG_HOME");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  qputenv("XDG_CONFIG_HOME", fixture.config.toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); qputenv("XDG_CONFIG_HOME", oldConfig); });
  const auto log = fixture.root.filePath("systemctl.log");
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 0\n", true));
  const auto wants = fixture.config + "/systemd/user/default.target.wants"; QVERIFY(QDir().mkpath(wants));
  QVERIFY(QFile::link("/usr/lib/systemd/user/omakade-sessiond.service", wants + "/omakade-sessiond.service"));
  // An old status protocol is insufficient even when the service is active.
  QLocalServer server; QVERIFY(server.listen(fixture.endpoint()));
  connect(&server, &QLocalServer::newConnection, &server, [&] {
    auto* peer = server.nextPendingConnection();
    connect(peer, &QLocalSocket::readyRead, peer, [peer] { peer->readAll(); peer->write("{\"result\":\"handled\"}\n"); peer->flush(); });
  });
  GuideClient::ensureResident(this);
  QTRY_VERIFY(([&] { QFile file(log); return file.open(QIODevice::ReadOnly) && file.readAll().contains("try-restart omakade-sessiond.service"); })());
  QFile file(log); QVERIFY(file.open(QIODevice::ReadOnly)); QVERIFY(file.readAll().contains("reenable omakade-sessiond.service"));
  server.close(); QLocalServer::removeServer(fixture.endpoint());
  QString first, merged;
  GuideClient::requestShortcut({}, this, [&](const QString& reply, const QJsonObject&) { first = reply; });
  GuideClient::requestShortcut({}, this, [&](const QString& reply, const QJsonObject&) { merged = reply; });
  QCOMPARE(merged, QString("handled")); QTRY_COMPARE(first, QString("unavailable"));
}

void ResidentGuideTests::enablesServiceOnce() {
  Fixture fixture;
  const auto state = fixture.root.filePath("state"), marker = state + "/omakade/sessiond-enabled";
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH"), oldConfig = qgetenv("XDG_CONFIG_HOME"), oldState = qgetenv("XDG_STATE_HOME");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  qputenv("XDG_CONFIG_HOME", fixture.config.toUtf8()); qputenv("XDG_STATE_HOME", state.toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); qputenv("XDG_CONFIG_HOME", oldConfig); qputenv("XDG_STATE_HOME", oldState); });
  const auto log = fixture.root.filePath("systemctl.log");
  const auto calls = [&] { QFile file(log); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); };
  // A failed enable, such as on a masked unit, leaves no marker, so the next run tries again.
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 1\n", true));
  GuideClient::ensureResident(this); QTRY_VERIFY(!property("guideStarting").toBool());
  QVERIFY(calls().contains("--user enable omakade-sessiond.service")); QVERIFY(!QFileInfo::exists(marker));
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 0\n", true));
  QFile::remove(log); GuideClient::ensureResident(this); QTRY_VERIFY(!property("guideStarting").toBool());
  QVERIFY(calls().contains("--user enable omakade-sessiond.service")); QVERIFY(QFileInfo::exists(marker));
  // Once enabled, a later `systemctl --user disable` stays in force.
  QFile::remove(log); GuideClient::ensureResident(this); QTRY_VERIFY(!property("guideStarting").toBool());
  QVERIFY(calls().contains("is-active")); QVERIFY(!calls().contains("enable"));
}

void ResidentGuideTests::enablesServiceOffOmarchy() {
  // Enabling alone only sets the service to start at login, once, and never starts it.
  Fixture fixture;
  const auto state = fixture.root.filePath("state"), marker = state + "/omakade/sessiond-enabled";
  const auto oldPath = qgetenv("PATH"), oldState = qgetenv("XDG_STATE_HOME");
  qputenv("PATH", fixture.environment.value("PATH").toUtf8()); qputenv("XDG_STATE_HOME", state.toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("PATH", oldPath); qputenv("XDG_STATE_HOME", oldState); });
  const auto log = fixture.root.filePath("systemctl.log");
  const auto calls = [&] { QFile file(log); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); };
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 0\n", true));
  bool done = false;
  GuideClient::enableResidentOnce(this, [&] { done = true; }); QTRY_VERIFY(done);
  QCOMPARE(calls(), QByteArray("--user enable omakade-sessiond.service\n")); QVERIFY(QFileInfo::exists(marker));
  QFile::remove(log); done = false;
  GuideClient::enableResidentOnce(this, [&] { done = true; }); QVERIFY(done);
  QVERIFY(calls().isEmpty());
}

void ResidentGuideTests::startsRecorderOffOmarchy() {
  // Opening Omakade off Omarchy with recording on also starts the recorder for this login,
  // such as the first login after updating from 1.18, and on every later open too.
  Fixture fixture;
  const auto state = fixture.root.filePath("state"), marker = state + "/omakade/sessiond-enabled";
  const auto oldPath = qgetenv("PATH"), oldState = qgetenv("XDG_STATE_HOME");
  qputenv("PATH", fixture.environment.value("PATH").toUtf8()); qputenv("XDG_STATE_HOME", state.toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("PATH", oldPath); qputenv("XDG_STATE_HOME", oldState); });
  const auto log = fixture.root.filePath("systemctl.log");
  const auto calls = [&] { QFile file(log); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); };
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 0\n", true));
  bool done = false;
  GuideClient::setUpRecorder(this, true, [&] { done = true; }); QTRY_VERIFY(done);
  QCOMPARE(calls(), QByteArray("--user enable omakade-sessiond.service\n--user start omakade-sessiond.service\n"));
  QVERIFY(QFileInfo::exists(marker));
  QFile::remove(log); done = false;
  GuideClient::setUpRecorder(this, true, [&] { done = true; }); QTRY_VERIFY(done);
  QCOMPARE(calls(), QByteArray("--user start omakade-sessiond.service\n"));
  // With recording off nothing is started.
  QFile::remove(log); done = false;
  GuideClient::setUpRecorder(this, false, [&] { done = true; }); QVERIFY(done);
  QVERIFY(calls().isEmpty());
  QVERIFY(QFile::remove(marker)); done = false;
  GuideClient::setUpRecorder(this, false, [&] { done = true; }); QTRY_VERIFY(done);
  QCOMPARE(calls(), QByteArray("--user enable omakade-sessiond.service\n"));
}

void ResidentGuideTests::reconnectRefreshesEnvironment() {
  Fixture fixture;
  QVERIFY(QDir().mkpath(fixture.runtime + "/hypr/new-test"));
  QVERIFY(writeTestFile(fixture.runtime + "/hypr/new-test/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-new\n"));
  QVERIFY(writeTestFile(fixture.runtime + "/wayland-new", ""));
  QLocalServer newer; QVERIFY(newer.listen(fixture.runtime + "/hypr/new-test/.socket2.sock"));
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho HYPRLAND_INSTANCE_SIGNATURE=new-test\necho WAYLAND_DISPLAY=wayland-new\n", true));
  auto resolved = GuideEnvironment::resolve(fixture.environment);
  QCOMPARE(resolved.value("HYPRLAND_INSTANCE_SIGNATURE"), "new-test");
  QCOMPARE(resolved.value("WAYLAND_DISPLAY"), "wayland-new");
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\nexit 1\n", true));
  fixture.events.close(); newer.close();
  QVERIFY(QDir().mkpath(fixture.runtime + "/hypr/discovered"));
  QVERIFY(writeTestFile(fixture.runtime + "/hypr/discovered/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-paired\n"));
  QVERIFY(writeTestFile(fixture.runtime + "/wayland-paired", ""));
  QVERIFY(writeTestFile(fixture.runtime + "/wayland-newest", ""));
  QLocalServer events; QVERIFY(events.listen(fixture.runtime + "/hypr/discovered/.socket2.sock"));
  resolved = GuideEnvironment::resolve(fixture.environment);
  QCOMPARE(resolved.value("HYPRLAND_INSTANCE_SIGNATURE"), "discovered");
  QCOMPARE(resolved.value("WAYLAND_DISPLAY"), "wayland-paired");
}

void ResidentGuideTests::preparingDeadlineOwnsDecision() {
  Fixture fixture;
  QProcess game; game.start("sleep", {"30"}); QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId())); QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll(); const auto start = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();
  const auto clients = QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x123"}, {"monitor", 0}}}).toJson(QJsonDocument::Compact);
  // Two serial reconciliations take 1.9 s. The late second snapshot must not
  // process the request after the 1.5 s preparing response.
  QVERIFY(writeTestFile(fixture.bin + "/hyprctl", "#!/bin/sh\nsleep .95\ncase \"$2\" in\nclients) echo '" + clients + "';;\nactivewindow) echo '{}';;\n*) echo '[]';;\nesac\n", true));
  const auto shellLog = fixture.root.filePath("shell.log");
  QVERIFY(writeTestFile(fixture.bin + "/omarchy-shell", "#!/bin/sh\necho \"$@\" >> '" + shellLog.toUtf8() + "'\necho ok\n", true));
  QProcess daemon; daemon.setProcessEnvironment(fixture.environment); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted()); const auto cleanup = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  QTRY_VERIFY(QFileInfo::exists(fixture.endpoint()));
  QLocalSocket publish; publish.connectToServer(fixture.endpoint()); QVERIFY(publish.waitForConnected());
  publish.write(QJsonDocument(QJsonObject{{"action", "publish"}, {"sessions", QJsonArray{QJsonObject{{"pid", game.processId()}, {"procStart", start}, {"source", "Fixture"}, {"path", "test"}}}}}).toJson(QJsonDocument::Compact) + '\n'); publish.flush();
  QVERIFY(publish.waitForReadyRead());
  QLocalSocket socket; socket.connectToServer(fixture.endpoint()); QVERIFY(socket.waitForConnected());
  QElapsedTimer elapsed; elapsed.start(); socket.write("{\"action\":\"shortcut\"}\n"); socket.flush();
  QVERIFY(socket.waitForReadyRead(1900));
  QCOMPARE(QJsonDocument::fromJson(socket.readAll()).object().value("result").toString(), "preparing");
  QVERIFY(elapsed.elapsed() < 1900);
  QTest::qWait(1100);
  QFile log(shellLog); if (log.open(QIODevice::ReadOnly)) QVERIFY(!log.readAll().contains("summon"));
}

void ResidentGuideTests::failedProvisionRetries() {
  Fixture fixture;
  QFile::remove(fixture.config + "/omarchy/shell.json");
  const auto log = fixture.root.filePath("ensure.log"), ready = fixture.root.filePath("shell-ready");
  QVERIFY(writeTestFile(fixture.bin + "/hyprctl", "#!/bin/sh\n[ \"$2\" = activewindow ] && echo '{}' || echo '[]'\n", true));
  QVERIFY(writeTestFile(
      fixture.bin + "/omarchy-shell",
      "#!/bin/sh\n"
      "if [ -f '" + ready.toUtf8() + "' ]; then\n"
      "  [ \"$2\" = enablePlugin ] && echo '{\"plugins\":[{\"id\":\"omakade.guide\"}]}' > '" +
          fixture.config.toUtf8() + "/omarchy/shell.json'\n"
      "  echo ok; exit 0\n"
      "fi\n"
      "echo failed >> '" + log.toUtf8() + "'\nexit 1\n",
      true));
  QProcess daemon; daemon.setProcessEnvironment(fixture.environment); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted()); const auto cleanup = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  // The marker is written only once the shell has decided to fail the first attempt.
  QTRY_VERIFY(QFileInfo(log).size() > 0);
  QVERIFY(writeTestFile(ready, "ready"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(fixture.root.filePath("state/omakade/guide-plugin-enabled")), 10000);
}


void ResidentGuideTests::justStartedResidentIsNotRestarted() {
  Fixture fixture;
  const auto log = fixture.root.filePath("systemctl.log");
  timespec now{}; ::clock_gettime(CLOCK_MONOTONIC, &now);
  const auto entered = qint64(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\n[ \"$2\" = show ] && echo " + QByteArray::number(entered) + "\nexit 0\n", true));
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); });
  QLocalServer server;
  connect(&server, &QLocalServer::newConnection, &server, [&] {
    auto* peer = server.nextPendingConnection();
    connect(peer, &QLocalSocket::readyRead, peer, [peer] { peer->readAll(); peer->write("{\"result\":\"handled\",\"ready\":true}\n"); peer->flush(); });
  });
  QTimer::singleShot(400, &server, [&] { QVERIFY(server.listen(fixture.endpoint())); });
  QString result;
  GuideClient::requestShortcut({}, this, [&](const QString& reply, const QJsonObject&) { result = reply; });
  QTRY_COMPARE(result, QString("handled"));
  QFile file(log); QVERIFY(file.open(QIODevice::ReadOnly)); const auto calls = file.readAll();
  QVERIFY(calls.contains("ActiveEnterTimestampMonotonic")); QVERIFY(!calls.contains("try-restart")); QVERIFY(!calls.contains("--user start"));
}
void ResidentGuideTests::staleResidentIsRestarted() {
  Fixture fixture;
  const auto log = fixture.root.filePath("systemctl.log");
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\n[ \"$2\" = show ] && echo 1\nexit 0\n", true));
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); });
  GuideClient::ensureResident(this);
  QTRY_VERIFY(([&] { QFile file(log); return file.open(QIODevice::ReadOnly) && file.readAll().contains("try-restart"); })());
  QTRY_VERIFY(!property("guideStarting").toBool());
}
void ResidentGuideTests::restartsMismatchedDaemonVersion() {
  Fixture fixture;
  const auto log = fixture.root.filePath("systemctl.log");
  const auto state = fixture.root.filePath("state");
  QVERIFY(QDir().mkpath(state + "/omakade"));
  QVERIFY(writeTestFile(state + "/omakade/sessiond-enabled", ""));
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 0\n", true));
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH"), oldState = qgetenv("XDG_STATE_HOME");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  qputenv("XDG_STATE_HOME", state.toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); qputenv("XDG_STATE_HOME", oldState); });
  QByteArray replyBody = "{\"result\":\"handled\",\"ready\":true,\"version\":\"1.20.1\"}\n";
  QLocalServer server; QVERIFY(server.listen(fixture.endpoint()));
  connect(&server, &QLocalServer::newConnection, &server, [&] {
    auto* peer = server.nextPendingConnection();
    connect(peer, &QLocalSocket::readyRead, peer, [peer, &replyBody] { peer->readAll(); peer->write(replyBody); peer->flush(); });
  });
  bool done = false;
  GuideClient::ensureResident(this, [&] { done = true; });
  QTRY_VERIFY(done);
  {
    QFile file(log); QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll().contains("try-restart omakade-sessiond.service"));
  }
  // A matching daemon version is left untouched with zero systemctl calls.
  QFile::remove(log);
  replyBody = QByteArray("{\"result\":\"handled\",\"ready\":true,\"version\":\"") + OMAKADE_VERSION + "\"}\n";
  done = false;
  GuideClient::ensureResident(this, [&] { done = true; });
  QTRY_VERIFY(done);
  QVERIFY(!QFileInfo::exists(log));
}
// After an update the old service keeps running from its deleted file. The first shortcut or
// Home press restarts it before opening the guide, but never while a guide is open.
void ResidentGuideTests::shortcutRestartsReplacedDaemon() {
  Fixture fixture;
  const auto log = fixture.root.filePath("systemctl.log"), state = fixture.root.filePath("state");
  QVERIFY(QDir().mkpath(state + "/omakade")); QVERIFY(writeTestFile(state + "/omakade/sessiond-enabled", ""));
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\nexit 0\n", true));
  const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldPath = qgetenv("PATH"), oldState = qgetenv("XDG_STATE_HOME");
  qputenv("XDG_RUNTIME_DIR", fixture.runtime.toUtf8()); qputenv("PATH", fixture.environment.value("PATH").toUtf8());
  qputenv("XDG_STATE_HOME", state.toUtf8());
  const auto cleanup = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); qputenv("PATH", oldPath); qputenv("XDG_STATE_HOME", oldState); });
  const QString binary = fixture.root.filePath("omakade-sessiond");
  QVERIFY(QFile::copy(QStandardPaths::findExecutable("sleep"), binary));
  QProcess replaced; replaced.start(binary, {"30"}); QVERIFY(replaced.waitForStarted());
  const auto stop = qScopeGuard([&] { replaced.kill(); replaced.waitForFinished(); });
  QVERIFY(QFile::remove(binary));
  QJsonObject status{{"opened", true}}; QStringList actions;
  QLocalServer server; QVERIFY(server.listen(fixture.endpoint()));
  connect(&server, &QLocalServer::newConnection, &server, [&] {
    auto* peer = server.nextPendingConnection();
    connect(peer, &QLocalSocket::readyRead, peer, [&, peer] {
      const auto action = QJsonDocument::fromJson(peer->readAll()).object().value("action").toString();
      if (action == "shortcut") { QFile file(log); actions.append(file.open(QIODevice::ReadOnly) && file.readAll().contains("try-restart omakade-sessiond.service") ? "after restart" : "no restart"); }
      QJsonObject reply{{"result", "handled"}, {"ready", true}, {"version", OMAKADE_VERSION}};
      for (auto it = status.begin(); it != status.end(); ++it) reply.insert(it.key(), it.value());
      peer->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n'); peer->flush();
    });
  });
  QString result; const auto done = [&](const QString& reply, const QJsonObject&) { result = reply; };
  // Open, on its way, and unknown all leave the service alone. Only a closed guide restarts it.
  for (const QJsonObject& kept : {QJsonObject{{"opened", true}}, QJsonObject{{"opened", false}, {"opening", true}}, QJsonObject{}}) {
    status = kept; result.clear(); actions.clear();
    GuideClient::requestShortcut({}, this, done); QTRY_COMPARE(result, QString("handled"));
    QCOMPARE(actions, QStringList{"no restart"});
  }
  status = {{"opened", false}, {"opening", false}}; result.clear(); actions.clear();
  GuideClient::requestShortcut({}, this, done); QTRY_COMPARE(result, QString("handled"));
  QCOMPARE(actions, QStringList{"after restart"});
}
void ResidentGuideTests::ambiguousEnvironmentIsUnavailable() {
  Fixture fixture;
  QVERIFY(QDir().mkpath(fixture.runtime + "/hypr/second"));
  QVERIFY(writeTestFile(fixture.runtime + "/hypr/second/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-second\n"));
  QVERIFY(writeTestFile(fixture.runtime + "/wayland-second", ""));
  QLocalServer second; QVERIFY(second.listen(fixture.runtime + "/hypr/second/.socket2.sock"));
  auto environment = fixture.environment; environment.remove("HYPRLAND_INSTANCE_SIGNATURE"); environment.remove("WAYLAND_DISPLAY");
  auto resolved = GuideEnvironment::resolve(environment);
  QVERIFY(resolved.value("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()); QVERIFY(resolved.value("WAYLAND_DISPLAY").isEmpty());
  // A manager Wayland hint selects its paired instance, irrespective of mtime.
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\necho WAYLAND_DISPLAY=wayland-second\n", true));
  resolved = GuideEnvironment::resolve(environment);
  QCOMPARE(resolved.value("HYPRLAND_INSTANCE_SIGNATURE"), "second"); QCOMPARE(resolved.value("WAYLAND_DISPLAY"), "wayland-second");
  // Reachable sockets with a dead owner are not compositor candidates.
  QVERIFY(writeTestFile(fixture.runtime + "/hypr/second/hyprland.lock", "999999999\nwayland-second\n"));
  resolved = GuideEnvironment::resolve(environment);
  QCOMPARE(resolved.value("HYPRLAND_INSTANCE_SIGNATURE"), "test"); QCOMPARE(resolved.value("WAYLAND_DISPLAY"), "test");
  QVERIFY(writeTestFile(fixture.runtime + "/hypr/second/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-second\n"));
  QVERIFY(writeTestFile(fixture.bin + "/systemctl", "#!/bin/sh\nexit 1\n", true));
  QProcess daemon; daemon.setProcessEnvironment(environment); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted()); const auto cleanupDaemon = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  QTRY_VERIFY(QFileInfo::exists(fixture.endpoint()));
  QLocalSocket shortcut; shortcut.connectToServer(fixture.endpoint()); QVERIFY(shortcut.waitForConnected());
  QElapsedTimer elapsed; elapsed.start(); shortcut.write("{\"action\":\"shortcut\"}\n"); shortcut.flush();
  QVERIFY(shortcut.waitForReadyRead(500));
  QCOMPARE(QJsonDocument::fromJson(shortcut.readAll()).object().value("result").toString(), "fallback");
  QVERIFY(elapsed.elapsed() < 500);
}

void ResidentGuideTests::gameLaunchCancelsRescan() {
  Fixture fixture;
  QFile::remove(fixture.config + "/omarchy/shell.json");
  const auto log = fixture.root.filePath("shell.log"), clientsFile = fixture.root.filePath("clients.json");
  // The fake shell answers ping once the launch is published, within the daemon's 500 ms
  // shell timeout, so the launch lands between ping and rescan even on a loaded machine.
  const auto flag = fixture.root.filePath("published");
  QVERIFY(writeTestFile(clientsFile, "[]"));
  QVERIFY(writeTestFile(fixture.bin + "/hyprctl", "#!/bin/sh\ncase \"$2\" in\nclients) cat '" + clientsFile.toUtf8() + "';;\nactivewindow) echo '{}';;\n*) echo '[]';;\nesac\n", true));
  QVERIFY(writeTestFile(fixture.bin + "/omarchy-shell", "#!/bin/sh\necho \"$@\" >> '" + log.toUtf8() + "'\n[ \"$2\" = ping ] && { for i in $(seq 45); do [ -e '" + flag.toUtf8() + "' ] && break; sleep .01; done; echo ok; exit; }\necho unknown\n", true));
  QProcess game; game.start("sleep", {"30"}); QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId())); QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll(); const auto start = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();
  QProcess daemon; daemon.setProcessEnvironment(fixture.environment); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted()); const auto cleanupDaemon = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  QTRY_VERIFY(QFileInfo::exists(log));
  QVERIFY(writeTestFile(clientsFile, QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x123"}}}).toJson(QJsonDocument::Compact)));
  QLocalSocket publish; publish.connectToServer(fixture.endpoint()); QVERIFY(publish.waitForConnected());
  publish.write(QJsonDocument(QJsonObject{{"action", "publish"}, {"sessions", QJsonArray{QJsonObject{{"pid", game.processId()}, {"procStart", start}, {"source", "Fixture"}, {"path", "test"}}}}}).toJson(QJsonDocument::Compact) + '\n'); publish.flush();
  QVERIFY(publish.waitForReadyRead());
  QVERIFY(writeTestFile(flag, ""));
  QTest::qWait(700);
  QFile calls(log); QVERIFY(calls.open(QIODevice::ReadOnly)); QVERIFY(!calls.readAll().contains("rescanPlugins"));
}

void ResidentGuideTests::parkedGameOutOfViewKeepsResume() {
  // A parked session keeps its game out of view. A controller's Home resumes it, as the
  // keyboard shortcut does, rather than opening the guide over a game nobody can see.
  Fixture fixture;
  QProcess game; game.start("sleep", {"30"}); QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId())); QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll(); const auto start = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();
  const auto clients = QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x123"}, {"monitor", 0}}}).toJson(QJsonDocument::Compact);
  QVERIFY(writeTestFile(fixture.bin + "/hyprctl", "#!/bin/sh\ncase \"$2\" in\nclients) echo '" + clients + "';;\nactivewindow) echo '{}';;\n*) echo '[]';;\nesac\n", true));
  const auto shellLog = fixture.root.filePath("shell.log");
  QVERIFY(writeTestFile(fixture.bin + "/omarchy-shell", "#!/bin/sh\necho \"$@\" >> '" + shellLog.toUtf8() + "'\necho ok\n", true));
  QProcess daemon; daemon.setProcessEnvironment(fixture.environment); daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted()); const auto cleanup = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  QTRY_VERIFY(QFileInfo::exists(fixture.endpoint()));
  const auto control = [&](const QJsonObject& request) {
    QLocalSocket socket; socket.connectToServer(fixture.endpoint());
    if (!socket.waitForConnected(1000)) return QJsonObject{};
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n'); socket.flush();
    if (!socket.waitForReadyRead(2500)) return QJsonObject{};
    return QJsonDocument::fromJson(socket.readAll()).object();
  };
  const QJsonObject session{{"pid", game.processId()}, {"procStart", start}, {"source", "Fixture"}, {"path", "test"}};
  QCOMPARE(control({{"action", "publish"}, {"sessions", QJsonArray{session}},
                    {"context", QJsonObject{{"gameModeActive", false}, {"gameModeParked", true}}}}).value("result").toString(), "handled");
  QTRY_VERIFY(control({{"action", "status"}}).value("hasGame").toBool());
  QCOMPARE(control({{"action", "shortcut"}, {"node", "event29"}}).value("result").toString(), "fallback");
  QCOMPARE(control({{"action", "shortcut"}}).value("result").toString(), "fallback");
  QCOMPARE(control({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(), "parked");
  QTest::qWait(200);
  QFile log(shellLog); if (log.open(QIODevice::ReadOnly)) QVERIFY(!log.readAll().contains("summon"));
}

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  // GuideClient records that it enabled the service under XDG_STATE_HOME; keep that out
  // of the real home.
  QTemporaryDir state;
  if (!state.isValid()) return 1;
  qputenv("XDG_STATE_HOME", QFile::encodeName(state.path()));
  ResidentGuideTests tests;
  // Several cases start the resident service and wait out its real deadlines. CTest runs
  // them in shards so each stays well inside its timeout without dropping a case.
  // Ordinary direct invocations still support QTest's individual-test arguments.
  if (argc != 2 || !QByteArray(argv[1]).startsWith("--test-shard="))
    return QTest::qExec(&tests, argc, argv);
  const QByteArray shardArgument(argv[1]);
  bool valid = false;
  const int shard = shardArgument.mid(sizeof("--test-shard=") - 1).toInt(&valid);
  constexpr int kShards = 3;  // Matches the shard range in tests/CMakeLists.txt.
  if (!valid || shard < 0 || shard >= kShards) return 2;
  QStringList arguments{QString::fromLocal8Bit(argv[0])};
  const QMetaObject* meta = tests.metaObject();
  int testIndex = 0;
  for (int index = meta->methodOffset(); index < meta->methodCount(); ++index) {
    const QMetaMethod method = meta->method(index);
    const QByteArray name = method.name();
    if (method.methodType() != QMetaMethod::Slot || method.parameterCount() != 0 ||
        name.endsWith("_data") || name == "init" || name == "cleanup" ||
        name == "initTestCase" || name == "cleanupTestCase") continue;
    if (testIndex++ % kShards == shard) arguments.append(QString::fromLatin1(name));
  }
  return QTest::qExec(&tests, arguments);
}
void ResidentGuideTests::prefixSessionFindsXodusGame() {
  // Xodus Nexus (pid 10) runs Valor Mortis under the user's service manager, in the game's
  // own prefix: its window belongs to pid 30, never to the process Omakade launched.
  QTemporaryDir root; QVERIFY(root.isValid());
  const auto prefix = root.path() + "/compatdata/43802bcbb9d5e7ea/pfx", other = root.path() + "/compatdata/8474125f9e2af4b9/pfx";
  QVERIFY(QDir().mkpath(prefix)); QVERIFY(QDir().mkpath(other));
  QVERIFY(QFile::link(prefix, root.path() + "/linked-pfx"));
  QHash<qint64, ResidentGuide::WindowProcess> table{
      {10, {100, "/tmp/.mount_Xodus/xodus-nexus.bin", {}}},
      {20, {200, "C:\\windows\\system32\\explorer.exe", prefix}},
      {30, {300, "Z:\\games\\.xodus-chain\\Game-Shipping.exe", root.path() + "/linked-pfx"}},
      {40, {400, "Z:\\games\\Gears.exe", other}},
      {50, {500, "/usr/bin/foot", {}}}};
  const ResidentGuide::WindowProcessLookup lookup = [&](qint64 pid) -> std::optional<ResidentGuide::WindowProcess> {
    if (!table.contains(pid)) return std::nullopt;
    return table.value(pid);
  };
  const QJsonObject launched{{"pid", 10}, {"procStart", 100}, {"source", "Xodus Nexus"}, {"appId", "43802bcbb9d5e7ea"},
                             {"winePrefix", prefix}, {"metadata", QJsonObject{{"title", "Valor Mortis"}}}};
  const auto windows = [](std::initializer_list<qint64> pids) {
    QJsonArray clients; for (const auto pid : pids) clients.append(QJsonObject{{"pid", pid}, {"address", QString("0x%1").arg(pid)}});
    return clients;
  };
  const auto session = ResidentGuide::prefixSession({launched}, windows({50, 20, 40, 30}), 50, lookup);
  QCOMPARE(session.value("pid").toLongLong(), 30);
  QCOMPARE(session.value("procStart").toLongLong(), 300);
  QCOMPARE(session.value("launcherPid").toLongLong(), 10);
  QCOMPARE(session.value("source").toString(), "Xodus Nexus");
  QCOMPARE(session.value("metadata").toMap().value("title").toString(), "Valor Mortis");
  // Wine's own windows, another game's prefix and native windows are not the game.
  QVERIFY(ResidentGuide::prefixSession({launched}, windows({10, 20, 40, 50}), 20, lookup).isEmpty());
  // A session without a prefix is never matched this way.
  auto plain = launched; plain.remove("winePrefix");
  QVERIFY(ResidentGuide::prefixSession({plain}, windows({30}), 30, lookup).isEmpty());
  // The focused game's window wins when two games share nothing but a launcher.
  auto gears = launched; gears.insert("winePrefix", other); gears.insert("appId", "8474125f9e2af4b9");
  QCOMPARE(ResidentGuide::prefixSession({launched, gears}, windows({30, 40}), 40, lookup).value("appId").toString(), "8474125f9e2af4b9");
  // The real reader keeps only the prefix of this process's environment.
  const auto self = ResidentGuide::readWindowProcess(QCoreApplication::applicationPid());
  QVERIFY(self.has_value()); QVERIFY(self->procStart > 0); QVERIFY(!self->program.isEmpty());
  QVERIFY(!ResidentGuide::readWindowProcess(1).has_value());
}

// A GOG game Omakade starts itself is recorded by its folder. Its game modes are kept under its
// store id, so the guide has to find that id before it can know the game is safe to pause.
void ResidentGuideTests::directGogGameFindsItsModes() {
  QTemporaryDir root; QVERIFY(root.isValid());
  const auto bin = root.path() + "/bin", runtime = root.path() + "/runtime",
             config = root.path() + "/config", data = root.path() + "/data";
  for (const auto& path : {bin, runtime + "/hypr/gog-test", config + "/omarchy/plugins/omakade.guide", data + "/omakade"})
    QVERIFY(QDir().mkpath(path));
  ::chmod(QFile::encodeName(runtime).constData(), 0700);
  const auto write = [](const QString& path, const QByteArray& contents, bool executable = false) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) return false;
    file.close();
    return !executable || QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  };
  QVERIFY(write(config + "/omarchy/plugins/omakade.guide/manifest.json", "{}"));
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  QProcess game; game.start("sleep", {"30"}); QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  qint64 start = -1;
  for (const auto& process : ProcFs::listProcesses()) if (process.pid == game.processId()) start = process.procStart;
  QVERIFY(start > 0);
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, data + "/omakade/library.sqlite3", "resident-direct-gog"));
    QSqlQuery q(database);
    QVERIFY(q.exec("CREATE TABLE heroic_games (game_key TEXT PRIMARY KEY, app_id TEXT NOT NULL, runner TEXT NOT NULL, "
                   "name TEXT NOT NULL, directory TEXT, observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO heroic_games VALUES('gog-direct:witcher', 'witcher', 'gog-direct', 'The Witcher', '/games/gog/witcher', 100)"));
    QVERIFY(q.exec("INSERT INTO heroic_games VALUES('gog:other', 'other', 'gog', 'Other', '/games/gog/witcher', 100)"));
    QVERIFY(q.exec("CREATE TABLE game_metadata (game_key TEXT PRIMARY KEY, payload TEXT NOT NULL)"));
    q.prepare("INSERT INTO game_metadata VALUES(?, ?)");
    q.addBindValue(QStringLiteral("GOG") + QChar(0) + QChar(0) + QStringLiteral("witcher"));
    q.addBindValue(QStringLiteral(R"({"gameModes":["Single player"]})")); QVERIFY(q.exec());
    QVERIFY(SessionDatabase::beginSession(database, "/games/gog/witcher", "GOG", QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
    database.close();
  }
  QSqlDatabase::removeDatabase("resident-direct-gog");
  const auto window = QJsonObject{{"pid", game.processId()}, {"address", "0x555"}, {"fullscreen", 1}, {"monitor", 0}};
  const auto summonFile = root.path() + "/summon.json";
  QVERIFY(write(bin + "/systemctl", "#!/bin/sh\n[ \"$2\" = show-environment ] || exit 1\necho HYPRLAND_INSTANCE_SIGNATURE=gog-test\necho WAYLAND_DISPLAY=wayland-test\n", true));
  QVERIFY(write(bin + "/hyprctl", "#!/bin/sh\nif [ \"$1\" = eval ]; then echo ok; exit; fi\ncase \"$2\" in\n"
      "activewindow) echo '" + QJsonDocument(window).toJson(QJsonDocument::Compact) + "';;\n"
      "clients) echo '" + QJsonDocument(QJsonArray{window}).toJson(QJsonDocument::Compact) + "';;\n"
      "monitors) echo '[{\"id\":0,\"name\":\"TEST-1\"}]';;\nesac\n", true));
  QVERIFY(write(bin + "/omarchy-shell", QString("#!/bin/sh\nif [ \"$2\" = summon ]; then printf '%s\\n' \"$4\" > '%1.tmp' && mv '%1.tmp' '%1'; fi\necho ok\n").arg(summonFile).toUtf8(), true));
  auto env = QProcessEnvironment::systemEnvironment();
  env.remove("HYPRLAND_INSTANCE_SIGNATURE"); env.remove("WAYLAND_DISPLAY");
  env.insert("PATH", bin + ':' + env.value("PATH")); env.insert("HOME", root.path());
  env.insert("XDG_RUNTIME_DIR", runtime); env.insert("TMPDIR", runtime); env.insert("XDG_CONFIG_HOME", config);
  env.insert("XDG_DATA_HOME", data); env.insert("XDG_STATE_HOME", root.path() + "/state"); env.insert("XDG_CACHE_HOME", root.path() + "/cache");
  QVERIFY(write(runtime + "/hypr/gog-test/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-test\n"));
  QVERIFY(write(runtime + "/wayland-test", ""));
  QLocalServer events; QVERIFY(events.listen(runtime + "/hypr/gog-test/.socket2.sock"));
  QProcess daemon; daemon.setProcessEnvironment(env);
  daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"}); QVERIFY(daemon.waitForStarted());
  const auto cleanupDaemon = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
  const auto control = [&](const QString& action) -> QJsonObject {
    QLocalSocket socket; socket.connectToServer(runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid()));
    if (!socket.waitForConnected(200)) return {};
    socket.write(QJsonDocument(QJsonObject{{"action", action}}).toJson(QJsonDocument::Compact) + '\n'); socket.flush();
    return socket.waitForReadyRead(1000) ? QJsonDocument::fromJson(socket.readAll().split('\n').first()).object() : QJsonObject{};
  };
  QTRY_VERIFY_WITH_TIMEOUT(control("status").value("hasGame").toBool(), 5000);
  QCOMPARE(control("toggle").value("result").toString(), QStringLiteral("handled"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(summonFile), 5000);
  QFile file(summonFile); QVERIFY(file.open(QIODevice::ReadOnly));
  const auto shown = QJsonDocument::fromJson(file.readAll()).object().value("data").toObject().value("game").toObject();
  QVERIFY(shown.value("canPause").toBool()); QVERIFY(shown.value("pauseWhileOpen").toBool());
}

void ResidentGuideTests::resolvesHeroicDirectoryHandoffAndRetroArchIds() {
  QTemporaryDir root;
  QVERIFY(root.isValid());
  const auto bin = root.path() + "/bin", runtime = root.path() + "/runtime",
             config = root.path() + "/config", data = root.path() + "/data";
  for (const auto& path : {bin, runtime, config + "/omarchy/plugins/omakade.guide",
                           config + "/omakade", data + "/omakade"})
    QVERIFY(QDir().mkpath(path));
  ::chmod(QFile::encodeName(runtime).constData(), 0700);
  const auto write = [](const QString& path, const QByteArray& contents, bool executable = false) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(contents) != contents.size()) return false;
    file.close();
    return !executable || QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  };
  QVERIFY(write(config + "/omarchy/plugins/omakade.guide/manifest.json", "{}"));
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  // Distinct game process (no launcher PID match): simulates Heroic handoff where sessiond
  // matches the game solely by its installation directory.
  QProcess game;
  game.start("sleep", {"30"});
  QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId()));
  QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll();
  const auto start = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();

  const auto databasePath = data + "/omakade/library.sqlite3";
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, databasePath, "resident-heroic-handoff"));
    QSqlQuery q(database);
    QVERIFY(q.exec(
        "CREATE TABLE heroic_games (game_key TEXT PRIMARY KEY, app_id TEXT NOT NULL, "
        "runner TEXT NOT NULL, name TEXT NOT NULL, directory TEXT, cover_path TEXT, "
        "hero_path TEXT, flatpak INTEGER NOT NULL DEFAULT 0, favorite INTEGER NOT NULL DEFAULT 0, "
        "hidden INTEGER NOT NULL DEFAULT 0, installed INTEGER NOT NULL DEFAULT 1, "
        "observed_at INTEGER NOT NULL)"));
    // Active installed Legendary game plus retired, uninstalled, and gog-direct entries at the
    // same directory: the guide must ignore the inactive/direct-GOG rows and resolve the unique
    // active Heroic record.
    QVERIFY(q.exec(
        "INSERT INTO heroic_games VALUES('legendary:hades-epic', 'hades-epic', 'legendary', "
        "'Hades', '/games/heroic/hades', '', '', 0, 0, 0, 1, 100)"));
    QVERIFY(q.exec(
        "INSERT INTO heroic_games VALUES('sideload:old-hades', 'old-hades', 'sideload', "
        "'Hades Old', '/games/heroic/hades', '', '', 0, 0, 0, 1, 0)"));
    QVERIFY(q.exec(
        "INSERT INTO heroic_games VALUES('gog:uninstalled-hades', 'hades-gog', 'gog', "
        "'Hades Uninstalled', '/games/heroic/hades', '', '', 0, 0, 0, 0, 100)"));
    QVERIFY(q.exec(
        "INSERT INTO heroic_games VALUES('gog-direct:direct-hades', 'hades-direct', 'gog-direct', "
        "'Hades Direct', '/games/heroic/hades', '', '', 0, 0, 0, 1, 100)"));
    QVERIFY(q.exec(
        "CREATE TABLE game_notes (source TEXT NOT NULL, runner TEXT NOT NULL, app_id TEXT NOT NULL, "
        "note TEXT NOT NULL, updated_at INTEGER NOT NULL, PRIMARY KEY(source, runner, app_id))"));
    QVERIFY(q.exec(
        "INSERT INTO game_notes VALUES('Heroic', 'legendary', 'hades-epic', 'Use Athena dash', 100)"));
    QVERIFY(q.exec(
        "INSERT INTO game_notes VALUES('Heroic', 'gog', 'hades-epic', 'Wrong GOG note', 200)"));
    QVERIFY(SessionDatabase::beginSession(database, "/games/heroic/hades", "Heroic",
                                          QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
    database.close();
  }
  QSqlDatabase::removeDatabase("resident-heroic-handoff");

  const auto active = QJsonDocument(QJsonObject{{"pid", game.processId()}, {"address", "0x555"}, {"fullscreen", 1}})
                          .toJson(QJsonDocument::Compact);
  const auto clients = QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x555"}, {"monitor", 0}}})
                           .toJson(QJsonDocument::Compact);
  const auto summonFile = root.path() + "/summon.json";
  QVERIFY(write(bin + "/systemctl",
                "#!/bin/sh\n[ \"$2\" = show-environment ] || exit 1\n"
                "echo HYPRLAND_INSTANCE_SIGNATURE=heroic-test\n"
                "echo WAYLAND_DISPLAY=wayland-test\n",
                true));
  QVERIFY(write(bin + "/hyprctl",
                "#!/bin/sh\n[ \"$HYPRLAND_INSTANCE_SIGNATURE\" = heroic-test ] || exit 1\n"
                "if [ \"$1\" = eval ]; then echo ok; exit; fi\n"
                "case \"$2\" in\n"
                "activewindow) echo '" + active + "';;\n"
                "clients) echo '" + clients + "';;\n"
                "monitors) echo '[{\"id\":0,\"name\":\"TEST-1\"}]';;\n"
                "esac\n",
                true));
  QVERIFY(write(bin + "/omarchy-shell",
                QString(R"(#!/bin/sh
if [ "$2" = summon ]; then
  printf '%s\n' "$4" > '%1.tmp' && mv '%1.tmp' '%1'
fi
echo ok
)").arg(summonFile).toUtf8(),
                true));

  auto env = QProcessEnvironment::systemEnvironment();
  env.remove("HYPRLAND_INSTANCE_SIGNATURE");
  env.remove("WAYLAND_DISPLAY");
  env.insert("PATH", bin + ':' + env.value("PATH"));
  env.insert("HOME", root.path());
  env.insert("XDG_RUNTIME_DIR", runtime);
  env.insert("TMPDIR", runtime);
  env.insert("XDG_CONFIG_HOME", config);
  env.insert("XDG_DATA_HOME", data);
  env.insert("XDG_STATE_HOME", root.path() + "/state");
  env.insert("XDG_CACHE_HOME", root.path() + "/cache");

  QVERIFY(QDir().mkpath(config + "/omakade"));
  QVERIFY(write(config + "/omakade/config.toml", "ask = true\n"));
  QVERIFY(QDir().mkpath(root.path() + "/.config/omarchy/defaults"));
  QVERIFY(write(root.path() + "/.config/omarchy/defaults/agent", "codex\n"));

  QVERIFY(QDir().mkpath(runtime + "/hypr/heroic-test"));
  QVERIFY(write(runtime + "/hypr/heroic-test/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-test\n"));
  QVERIFY(write(runtime + "/wayland-test", ""));
  QLocalServer events;
  QVERIFY(events.listen(runtime + "/hypr/heroic-test/.socket2.sock"));

  QProcess daemon;
  daemon.setProcessEnvironment(env);
  daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted());
  const auto cleanupDaemon = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });

  const QString controlSock = runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid());
  const auto sendControl = [&](const QJsonObject& cmd) -> QJsonObject {
    QLocalSocket s;
    s.connectToServer(controlSock);
    if (!s.waitForConnected(200)) return {};
    s.write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    if (!s.waitForReadyRead(1000)) return {};
    return QJsonDocument::fromJson(s.readAll().split('\n').first()).object();
  };
  QTRY_VERIFY_WITH_TIMEOUT(sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);
  QCOMPARE(sendControl({{"action", "toggle"}}).value("result").toString(), QStringLiteral("handled"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(summonFile), 5000);

  QFile sf(summonFile);
  QVERIFY(sf.open(QIODevice::ReadOnly));
  const QJsonObject summoned = QJsonDocument::fromJson(sf.readAll()).object();
  // Personal note must NOT appear on CLI summon argv.
  QVERIFY(!summoned.value("data").toObject().value("game").toObject().contains("note"));
  QCOMPARE(summoned.value("data").toObject().value("game").toObject().value("title").toString(),
           QStringLiteral("Hades"));

  // Connecting to the authenticated guide socket and sending "opened" delivers the exact
  // runner-scoped personal note ("Use Athena dash", never the GOG runner's note).
  const QJsonObject backend = summoned.value("backend").toObject();
  QLocalSocket guideSock;
  guideSock.connectToServer(backend.value("socket").toString());
  QVERIFY(guideSock.waitForConnected(2000));
  guideSock.write(QJsonDocument(QJsonObject{
      {"version", GuidePayload::kVersion},
      {"token", backend.value("token").toString()},
      {"action", "opened"}}).toJson(QJsonDocument::Compact) + '\n');
  guideSock.flush();

  QString receivedNote;
  QTRY_VERIFY_WITH_TIMEOUT(([&] {
    if (guideSock.bytesAvailable() > 0 || guideSock.waitForReadyRead(100)) {
      for (const QByteArray& line : guideSock.readAll().split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const QJsonObject msg = QJsonDocument::fromJson(line).object();
        const QString n = msg.value("payload").toObject().value("data").toObject()
                              .value("game").toObject().value("note").toString();
        if (!n.isEmpty()) receivedNote = n;
      }
    }
    return !receivedNote.isEmpty();
  }()), 5000);
  QCOMPARE(receivedNote, QStringLiteral("Use Athena dash"));

  // ask-save-note appends the answer to the exact runner-scoped game_notes row and pushes the
  // updated note back over the guide socket.
  guideSock.write(QJsonDocument(QJsonObject{
      {"version", GuidePayload::kVersion},
      {"token", backend.value("token").toString()},
      {"action", "ask-save-note"},
      {"value", QJsonObject{{"text", "Take the Boon of Zeus next."}}}}).toJson(QJsonDocument::Compact) + '\n');
  guideSock.flush();
  QTRY_VERIFY_WITH_TIMEOUT(([&] {
    if (guideSock.bytesAvailable() > 0 || guideSock.waitForReadyRead(100)) {
      for (const QByteArray& line : guideSock.readAll().split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const QJsonObject msg = QJsonDocument::fromJson(line).object();
        const QString n = msg.value("payload").toObject().value("data").toObject()
                              .value("game").toObject().value("note").toString();
        if (!n.isEmpty()) receivedNote = n;
      }
    }
    return receivedNote.contains(QStringLiteral("Take the Boon of Zeus next."));
  }()), 5000);
  QVERIFY(receivedNote.contains(QStringLiteral("Use Athena dash")));
  QVERIFY(receivedNote.contains(QStringLiteral("Take the Boon of Zeus next.")));

  // A different answer is kept even when the note already ends with the same words.
  guideSock.write(QJsonDocument(QJsonObject{
      {"version", GuidePayload::kVersion},
      {"token", backend.value("token").toString()},
      {"action", "ask-save-note"},
      {"value", QJsonObject{{"text", "Zeus next."}}}}).toJson(QJsonDocument::Compact) + '\n');
  guideSock.flush();
  QTRY_VERIFY_WITH_TIMEOUT(([&] {
    if (guideSock.bytesAvailable() > 0 || guideSock.waitForReadyRead(100)) {
      for (const QByteArray& line : guideSock.readAll().split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const QJsonObject msg = QJsonDocument::fromJson(line).object();
        const QString n = msg.value("payload").toObject().value("data").toObject()
                              .value("game").toObject().value("note").toString();
        if (!n.isEmpty()) receivedNote = n;
      }
    }
    return receivedNote.endsWith(QStringLiteral("] Zeus next."));
  }()), 5000);
}

void ResidentGuideTests::epicGameStartedOutsideOmakadeShowsAchievements() {
  QTemporaryDir root;
  QVERIFY(root.isValid());
  const auto bin = root.path() + "/bin", runtime = root.path() + "/runtime",
             config = root.path() + "/config", data = root.path() + "/data";
  for (const auto& path : {bin, runtime, config + "/omarchy/plugins/omakade.guide",
                           config + "/omakade", data + "/omakade"})
    QVERIFY(QDir().mkpath(path));
  ::chmod(QFile::encodeName(runtime).constData(), 0700);
  const auto write = [](const QString& path, const QByteArray& contents, bool executable = false) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(contents) != contents.size()) return false;
    file.close();
    return !executable || QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  };
  QVERIFY(write(config + "/omarchy/plugins/omakade.guide/manifest.json", "{}"));
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  // Started by Epic's own launcher, so the session has only the install folder.
  QProcess game;
  game.start("sleep", {"30"});
  QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId()));
  QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll();
  const auto start = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();

  const auto databasePath = data + "/omakade/library.sqlite3";
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, databasePath, "resident-epic-achievements"));
    QSqlQuery q(database);
    QVERIFY(q.exec("CREATE TABLE epic_games (game_id TEXT PRIMARY KEY, record TEXT NOT NULL, "
                   "favorite INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0, "
                   "observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO epic_games VALUES('HikeApp', "
                   "'{\"path\":\"/games/epic/hike\",\"title\":\"Fixture Hike\"}', 0, 0, 100)"));
    QVERIFY(q.exec("CREATE TABLE achievements (app_id TEXT, title TEXT, description TEXT, icon_url TEXT, "
                   "icon_path TEXT, unlocked INTEGER, unlock_time INTEGER, rarity REAL, hidden INTEGER)"));
    // The bare name belongs to another source, so its row is not this game's.
    QVERIFY(q.exec("INSERT INTO achievements VALUES "
                   "('epic:HikeApp', 'Summit', '', '', '', 1, 1700000000, 50, 0), "
                   "('epic:HikeApp', 'Feather', '', '', '', 0, 0, 10, 0), "
                   "('epic:HikeApp', 'Fisher', '', '', '', 0, 0, 5, 0), "
                   "('HikeApp', 'Other', '', '', '', 1, 1700000000, 5, 0)"));
    QVERIFY(SessionDatabase::beginSession(database, "/games/epic/hike", "Epic Games",
                                          QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
    database.close();
  }
  QSqlDatabase::removeDatabase("resident-epic-achievements");

  const auto active = QJsonDocument(QJsonObject{{"pid", game.processId()}, {"address", "0x555"}, {"fullscreen", 1}})
                          .toJson(QJsonDocument::Compact);
  const auto clients = QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x555"}, {"monitor", 0}}})
                           .toJson(QJsonDocument::Compact);
  const auto summonFile = root.path() + "/summon.json";
  QVERIFY(write(bin + "/systemctl",
                "#!/bin/sh\n[ \"$2\" = show-environment ] || exit 1\n"
                "echo HYPRLAND_INSTANCE_SIGNATURE=epic-test\n"
                "echo WAYLAND_DISPLAY=wayland-test\n",
                true));
  QVERIFY(write(bin + "/hyprctl",
                "#!/bin/sh\n[ \"$HYPRLAND_INSTANCE_SIGNATURE\" = epic-test ] || exit 1\n"
                "if [ \"$1\" = eval ]; then echo ok; exit; fi\n"
                "case \"$2\" in\n"
                "activewindow) echo '" + active + "';;\n"
                "clients) echo '" + clients + "';;\n"
                "monitors) echo '[{\"id\":0,\"name\":\"TEST-1\"}]';;\n"
                "esac\n",
                true));
  QVERIFY(write(bin + "/omarchy-shell",
                QString(R"(#!/bin/sh
if [ "$2" = summon ]; then
  printf '%s\n' "$4" > '%1.tmp' && mv '%1.tmp' '%1'
fi
echo ok
)").arg(summonFile).toUtf8(),
                true));

  auto env = QProcessEnvironment::systemEnvironment();
  env.remove("HYPRLAND_INSTANCE_SIGNATURE");
  env.remove("WAYLAND_DISPLAY");
  env.insert("PATH", bin + ':' + env.value("PATH"));
  env.insert("HOME", root.path());
  env.insert("XDG_RUNTIME_DIR", runtime);
  env.insert("TMPDIR", runtime);
  env.insert("XDG_CONFIG_HOME", config);
  env.insert("XDG_DATA_HOME", data);
  env.insert("XDG_STATE_HOME", root.path() + "/state");
  env.insert("XDG_CACHE_HOME", root.path() + "/cache");

  QVERIFY(QDir().mkpath(config + "/omakade"));
  QVERIFY(write(config + "/omakade/config.toml", "ask = true\n"));
  QVERIFY(QDir().mkpath(root.path() + "/.config/omarchy/defaults"));
  QVERIFY(write(root.path() + "/.config/omarchy/defaults/agent", "codex\n"));

  QVERIFY(QDir().mkpath(runtime + "/hypr/epic-test"));
  QVERIFY(write(runtime + "/hypr/epic-test/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-test\n"));
  QVERIFY(write(runtime + "/wayland-test", ""));
  QLocalServer events;
  QVERIFY(events.listen(runtime + "/hypr/epic-test/.socket2.sock"));

  QProcess daemon;
  daemon.setProcessEnvironment(env);
  daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted());
  const auto cleanupDaemon = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });

  const QString controlSock = runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid());
  const auto sendControl = [&](const QJsonObject& cmd) -> QJsonObject {
    QLocalSocket s;
    s.connectToServer(controlSock);
    if (!s.waitForConnected(200)) return {};
    s.write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    if (!s.waitForReadyRead(1000)) return {};
    return QJsonDocument::fromJson(s.readAll().split('\n').first()).object();
  };
  QTRY_VERIFY_WITH_TIMEOUT(sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);
  QCOMPARE(sendControl({{"action", "toggle"}}).value("result").toString(), QStringLiteral("handled"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(summonFile), 5000);

  QFile sf(summonFile);
  QVERIFY(sf.open(QIODevice::ReadOnly));
  const QJsonObject summoned = QJsonDocument::fromJson(sf.readAll()).object();
  QCOMPARE(summoned.value("data").toObject().value("game").toObject().value("title").toString(),
           QStringLiteral("Fixture Hike"));
  const QJsonObject backend = summoned.value("backend").toObject();
  QLocalSocket guideSock;
  guideSock.connectToServer(backend.value("socket").toString());
  QVERIFY(guideSock.waitForConnected(2000));
  guideSock.write(QJsonDocument(QJsonObject{
      {"version", GuidePayload::kVersion},
      {"token", backend.value("token").toString()},
      {"action", "opened"}}).toJson(QJsonDocument::Compact) + '\n');
  guideSock.flush();

  // The summon may carry the counts already; the socket then sends only what changed since.
  QJsonObject achievements = summoned.value("data").toObject().value("game").toObject()
                                 .value("achievements").toObject();
  QTRY_VERIFY_WITH_TIMEOUT(([&] {
    if (guideSock.bytesAvailable() > 0 || guideSock.waitForReadyRead(100)) {
      for (const QByteArray& line : guideSock.readAll().split('\n')) {
        const auto received = QJsonDocument::fromJson(line).object().value("payload").toObject()
                                  .value("data").toObject().value("game").toObject()
                                  .value("achievements").toObject();
        for (auto it = received.begin(); it != received.end(); ++it) achievements.insert(it.key(), it.value());
      }
    }
    return achievements.contains("items");
  }()), 5000);
  QCOMPARE(achievements.value("unlocked").toInt(), 1);
  QCOMPARE(achievements.value("total").toInt(), 3);
  QCOMPARE(achievements.value("items").toArray().size(), 3);
}

void ResidentGuideTests::steamAskSaveNoteHistoryAndGuideOnly() {
  QTemporaryDir root;
  QVERIFY(root.isValid());
  const auto bin = root.path() + "/bin";
  const auto runtime = root.path() + "/runtime";
  const auto config = root.path() + "/config";
  const auto data = root.path() + "/data";
  for (const auto& p : {bin, runtime, config + "/omarchy/plugins/omakade.guide",
                        config + "/omakade", root.path() + "/.config/omarchy/defaults",
                        data + "/omakade"}) {
    QVERIFY(QDir().mkpath(p));
  }
  ::chmod(QFile::encodeName(runtime).constData(), 0700);
  const auto write = [](const QString& path, const QByteArray& contents, bool exec = false) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    if (f.write(contents) != contents.size()) return false;
    f.close();
    return !exec || QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  };
  QVERIFY(write(config + "/omarchy/plugins/omakade.guide/manifest.json", "{}"));
  QVERIFY(write(config + "/omarchy/shell.json", R"({"plugins":[{"id":"omakade.guide"}]})"));
  QVERIFY(write(config + "/omakade/config.toml", "ask = true\n"));
  QVERIFY(write(root.path() + "/.config/omarchy/defaults/agent", "codex\n"));

  QProcess game;
  game.start("sleep", {"30"});
  QVERIFY(game.waitForStarted());
  const auto cleanupGame = qScopeGuard([&] { game.kill(); game.waitForFinished(); });
  QFile stat(QStringLiteral("/proc/%1/stat").arg(game.processId()));
  QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto rawStat = stat.readAll();
  const qint64 start = rawStat.mid(rawStat.lastIndexOf(')') + 2).simplified().split(' ')[19].toLongLong();

  const QString dbPath = data + "/omakade/library.sqlite3";
  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-steam-ask"));
    QSqlQuery q(db);
    QVERIFY(q.exec("CREATE TABLE games (app_id TEXT PRIMARY KEY, title TEXT, favorite INTEGER, hidden INTEGER)"));
    QVERIFY(q.exec("CREATE TABLE installations (app_id TEXT PRIMARY KEY, library_path TEXT, install_dir TEXT, "
                   "cover_path TEXT, hero_path TEXT, logo_path TEXT, playtime_minutes INTEGER)"));
    QVERIFY(q.exec("CREATE TABLE game_link_members (group_id TEXT NOT NULL, source TEXT NOT NULL, "
                   "runner TEXT NOT NULL, app_id TEXT NOT NULL, is_primary INTEGER NOT NULL DEFAULT 0, "
                   "PRIMARY KEY(source, runner, app_id))"));
    QVERIFY(q.exec("CREATE TABLE game_notes (source TEXT NOT NULL, runner TEXT NOT NULL DEFAULT '', "
                   "app_id TEXT NOT NULL, note TEXT NOT NULL DEFAULT '', updated_at INTEGER NOT NULL DEFAULT 0, "
                   "PRIMARY KEY(source, runner, app_id))"));
    QVERIFY(q.exec("INSERT INTO games VALUES('1284210', 'Guild Wars 2', 1, 0)"));
    QVERIFY(q.exec("INSERT INTO installations VALUES('1284210', '/steam', 'GW2', '', '', '', 120)"));
    // Link Steam GW2 with a secondary Heroic member where BOTH members already hold distinct
    // notes so Save to Notes proves it preserves BOTH distinct notes without overwriting either.
    QVERIFY(q.exec("INSERT INTO game_link_members VALUES('grp-gw2', 'Heroic', 'legendary', 'gw2-epic', 1)"));
    QVERIFY(q.exec("INSERT INTO game_link_members VALUES('grp-gw2', 'Steam', '', '1284210', 0)"));
    QVERIFY(q.exec("INSERT INTO game_notes VALUES('Heroic', 'legendary', 'gw2-epic', 'Primary Heroic note', 50)"));
    QVERIFY(q.exec("INSERT INTO game_notes VALUES('Steam', '', '1284210', 'Secondary Steam note', 60)"));
    // Also create real Lutris, Faugus, and multi-game shared-prefix Battle.net tables matching
    // production schemas.
    QVERIFY(q.exec("CREATE TABLE lutris_games (id TEXT PRIMARY KEY, slug TEXT NOT NULL, name TEXT NOT NULL, "
                   "runner TEXT, directory TEXT, wine_prefix TEXT, observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO lutris_games VALUES('lut-42', 'lut-42', 'Lutris Test', 'wine', '/games/lutris/t', '/pfx/lut', 100)"));
    QVERIFY(q.exec("CREATE TABLE faugus_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                   "executable_path TEXT, wine_prefix TEXT, observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO faugus_games VALUES('faug-7', 'Faugus Test', '/games/faugus/run.exe', '/pfx/faug', 100)"));
    QVERIFY(q.exec("CREATE TABLE battlenet_games (game_id TEXT PRIMARY KEY, product_id TEXT NOT NULL, "
                   "name TEXT NOT NULL, install_path TEXT, wine_prefix TEXT, runner TEXT, observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO battlenet_games VALUES('bnet:wow', 'wow', 'World of Warcraft', '/bnet/wow', '/bnet/shared-pfx', 'proton', 100)"));
    QVERIFY(q.exec("INSERT INTO battlenet_games VALUES('bnet:fenris', 'fenris', 'Diablo IV', '/bnet/d4', '/bnet/shared-pfx', 'proton', 100)"));
    QVERIFY(q.exec("CREATE TABLE pcsx2_games (path TEXT PRIMARY KEY, game_id TEXT, serial TEXT, "
                   "name TEXT NOT NULL, observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO pcsx2_games VALUES('/roms/sotc.chd', 'sotc-id', 'SCUS-97472', 'Shadow of the Colossus', 100)"));
    QVERIFY(q.exec("CREATE TABLE retroarch_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                   "system TEXT, content_path TEXT, observed_at INTEGER NOT NULL)"));
    QVERIFY(q.exec("INSERT INTO retroarch_games VALUES('ra-minish', 'The Minish Cap', 'GBA', '/roms/gba/minish.gba', 100)"));
    QVERIFY(SessionDatabase::beginSession(db, "1284210", "Steam",
                                          QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-steam-ask");

  const QString activeFile = root.path() + "/hypr-active.json";
  const QString clientsFile = root.path() + "/hypr-clients.json";
  const QString codexDelayFlag = root.path() + "/codex-delay";
  const QString codexStartedFlag = root.path() + "/codex-started";
  const QString codexDoneFlag = root.path() + "/codex-done";
  const auto active = QJsonDocument(QJsonObject{{"pid", game.processId()}, {"address", "0x777"}, {"fullscreen", 1}})
                          .toJson(QJsonDocument::Compact);
  const auto clients = QJsonDocument(QJsonArray{QJsonObject{{"pid", game.processId()}, {"address", "0x777"}, {"monitor", 0}}})
                           .toJson(QJsonDocument::Compact);
  QVERIFY(write(activeFile, active));
  QVERIFY(write(clientsFile, clients));
  const auto summonFile = root.path() + "/summon.json";
  const auto fallbackLog = root.path() + "/fallback.log";
  const auto failSummonFlag = root.path() + "/fail-summon";

  QVERIFY(write(bin + "/systemctl",
                "#!/bin/sh\n[ \"$2\" = show-environment ] || exit 1\n"
                "echo HYPRLAND_INSTANCE_SIGNATURE=steam-ask-test\n"
                "echo WAYLAND_DISPLAY=wayland-test\n",
                true));
  QVERIFY(write(bin + "/hyprctl",
                QString("#!/bin/sh\n[ \"$HYPRLAND_INSTANCE_SIGNATURE\" = steam-ask-test ] || exit 1\n"
                        "if [ \"$1\" = eval ]; then echo ok; exit; fi\n"
                        "case \"$2\" in\n"
                        "activewindow) cat '%1';;\n"
                        "clients) cat '%2';;\n"
                        "monitors) echo '[{\"id\":0,\"name\":\"TEST-1\"}]';;\n"
                        "esac\n").arg(activeFile, clientsFile).toUtf8(),
                true));
  QVERIFY(write(bin + "/omarchy-shell",
                QString(R"SH(#!/bin/sh
if [ "$2" = summon ]; then
  if [ -f '%2' ]; then exit 1; fi
  printf '%s\n' "$4" > '%1.tmp' && mv '%1.tmp' '%1'
  echo ok
  exit 0
fi
if [ "$2" = call ] && [ "$4" = state ]; then
  if [ -f '%1' ]; then
    tok=$(sed -n 's/.*"token":"\([^"]*\)".*/\1/p' '%1')
    printf '{"opened":true,"opening":false,"token":"%s"}\n' "$tok"
    exit 0
  fi
  echo '{"opened":false,"opening":false,"token":""}'
  exit 0
fi
echo ok
)SH").arg(summonFile, failSummonFlag).toUtf8(),
                true));
  QVERIFY(write(bin + "/omakade",
                QString("#!/bin/sh\nprintf '%s\\n' \"$*\" >> '%1'\n").arg(fallbackLog).toUtf8(),
                true));
  QVERIFY(write(bin + "/codex",
                QString("#!/bin/sh\n"
                        "if [ \"$1\" = --version ]; then echo 'codex-cli 0.179.0'; exit 0; fi\n"
                        "cat >/dev/null\n"
                        "if [ -f '%1' ]; then\n"
                        "  echo started > '%2'\n"
                        "  sleep 0.5\n"
                        "fi\n"
                        "echo '{\"type\":\"item.completed\",\"item\":{\"id\":\"i1\",\"type\":\"agent_message\",\"text\":\"Check the north shrine.\"}}'\n"
                        "echo '{\"type\":\"turn.completed\"}'\n"
                        "if [ -f '%1' ]; then echo done > '%3'; fi\n")
                    .arg(codexDelayFlag, codexStartedFlag, codexDoneFlag).toUtf8(),
                true));

  auto env = QProcessEnvironment::systemEnvironment();
  env.remove("HYPRLAND_INSTANCE_SIGNATURE");
  env.remove("WAYLAND_DISPLAY");
  env.insert("PATH", bin + ':' + env.value("PATH"));
  env.insert("HOME", root.path());
  env.insert("XDG_RUNTIME_DIR", runtime);
  env.insert("TMPDIR", runtime);
  env.insert("XDG_CONFIG_HOME", config);
  env.insert("XDG_DATA_HOME", data);
  env.insert("XDG_STATE_HOME", root.path() + "/state");
  env.insert("XDG_CACHE_HOME", root.path() + "/cache");

  QVERIFY(QDir().mkpath(runtime + "/hypr/steam-ask-test"));
  QVERIFY(write(runtime + "/hypr/steam-ask-test/hyprland.lock", QByteArray::number(::getpid()) + "\nwayland-test\n"));
  QVERIFY(write(runtime + "/wayland-test", ""));
  QLocalServer events;
  QVERIFY(events.listen(runtime + "/hypr/steam-ask-test/.socket2.sock"));

  QProcess daemon;
  daemon.setProcessEnvironment(env);
  daemon.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon.waitForStarted());
  const auto cleanupDaemon = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });

  const QString controlSock = runtime + QStringLiteral("/omakade-guide-control-%1").arg(::getuid());
  const auto sendControl = [&](const QJsonObject& cmd) -> QJsonObject {
    QLocalSocket s;
    s.connectToServer(controlSock);
    if (!s.waitForConnected(200)) return {};
    s.write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    if (!s.waitForReadyRead(1000)) return {};
    return QJsonDocument::fromJson(s.readAll().split('\n').first()).object();
  };
  QTRY_VERIFY_WITH_TIMEOUT(sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);

  // 1. guideOnly: true via action="toggle" must NOT invoke --game-mode-fallback when shell summon fails.
  QVERIFY(write(failSummonFlag, "1"));
  QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
           QStringLiteral("handled"));
  QTest::qWait(300);
  QVERIFY(!QFileInfo::exists(fallbackLog));
  QFile::remove(failSummonFlag);

  // 2. guideOnly: true with home-opens-guide disabled returns "disabled"; with parked Game Mode
  // and an unfocused game returns "parked".
  QVERIFY(write(config + "/omakade/config.toml", "ask = true\nhome_button_opens_guide = false\n"));
  QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
           QStringLiteral("disabled"));
  QVERIFY(write(config + "/omakade/config.toml", "ask = true\nhome_button_opens_guide = true\n"));
  sendControl({{"action", "publish"}, {"context", QJsonObject{{"gameModeParked", true}}}});
  // Game window IS focused in activewindow, so force unfocused check via parked + non-focused is
  // covered by parkedGameOutOfViewKeepsResume; here confirm unparking succeeds cleanly.
  sendControl({{"action", "publish"}, {"context", QJsonObject{{"gameModeParked", false}}}});
  QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
           QStringLiteral("handled"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(summonFile), 5000);

  QFile sf(summonFile);
  QVERIFY(sf.open(QIODevice::ReadOnly));
  const QJsonObject backend = QJsonDocument::fromJson(sf.readAll()).object().value("backend").toObject();
  QString guideToken = backend.value("token").toString();
  QLocalSocket guideSock;
  guideSock.connectToServer(backend.value("socket").toString());
  QVERIFY(guideSock.waitForConnected(2000));
  const auto sendGuide = [&](const QString& action, const QJsonValue& val) {
    guideSock.write(QJsonDocument(QJsonObject{
        {"version", GuidePayload::kVersion},
        {"token", guideToken},
        {"action", action},
        {"value", val}}).toJson(QJsonDocument::Compact) + '\n');
    guideSock.flush();
  };
  sendGuide(QStringLiteral("opened"), {});

  // Double-clicking Save to Notes on a Steam game (absent runner!) must write one row (not fail on NULL).
  sendGuide(QStringLiteral("ask-save-note"), QJsonObject{{"text", "Follow the green story star."}});
  sendGuide(QStringLiteral("ask-save-note"), QJsonObject{{"text", "Follow the green story star."}});
  QString receivedNote;
  QTRY_VERIFY_WITH_TIMEOUT(([&] {
    if (guideSock.bytesAvailable() > 0 || guideSock.waitForReadyRead(100)) {
      for (const QByteArray& line : guideSock.readAll().split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const QString n = QJsonDocument::fromJson(line).object().value("payload").toObject()
                              .value("data").toObject().value("game").toObject().value("note").toString();
        if (!n.isEmpty()) receivedNote = n;
      }
    }
    return receivedNote.contains(QStringLiteral("Follow the green story star."));
  }()), 5000);
  QCOMPARE(receivedNote.count(QStringLiteral("Follow the green story star.")), 1);

  // Verify database rows stored runner == "" (non-null) for Steam AND preserved BOTH distinct
  // linked-group notes (Primary Heroic note + Secondary Steam note) across both members!
  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-steam-verify"));
    QSqlQuery q(db);
    QVERIFY(q.exec("SELECT runner, note FROM game_notes WHERE source = 'Steam' AND app_id = '1284210'"));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toString(), QStringLiteral(""));
    QVERIFY(!q.value(0).isNull());
    QVERIFY(q.value(1).toString().contains(QStringLiteral("Primary Heroic note")));
    QVERIFY(q.value(1).toString().contains(QStringLiteral("Secondary Steam note")));
    QVERIFY(q.value(1).toString().contains(QStringLiteral("Follow the green story star.")));
    QVERIFY(q.exec("SELECT note FROM game_notes WHERE source = 'Heroic' AND runner = 'legendary' AND app_id = 'gw2-epic'"));
    QVERIFY(q.next());
    QVERIFY(q.value(0).toString().contains(QStringLiteral("Primary Heroic note")));
    QVERIFY(q.value(0).toString().contains(QStringLiteral("Secondary Steam note")));
    QVERIFY(q.value(0).toString().contains(QStringLiteral("Follow the green story star.")));
    // Verify shared tiered resolver handles multi-game shared-prefix Battle.net unambiguously by
    // exact ID or install_path, while refusing ambiguous prefix-only lookups.
    const auto bnetById = InGameGuide::resolveLibraryNoteIdentity(
        db, QStringLiteral("Battle.net"), QStringLiteral(""), QStringLiteral("bnet:wow"),
        QStringLiteral("/bnet/wow"), QStringLiteral("/bnet/shared-pfx"));
    QCOMPARE(bnetById.status, InGameGuide::LibraryNoteResolveResult::Status::Found);
    QCOMPARE(bnetById.key.runner, QStringLiteral("proton"));
    QCOMPARE(bnetById.key.appId, QStringLiteral("bnet:wow"));
    const auto bnetByPath = InGameGuide::resolveLibraryNoteIdentity(
        db, QStringLiteral("Battle.net"), QStringLiteral(""), QStringLiteral("/bnet/d4"),
        QStringLiteral("/bnet/d4"), QStringLiteral("/bnet/shared-pfx"));
    QCOMPARE(bnetByPath.status, InGameGuide::LibraryNoteResolveResult::Status::Found);
    QCOMPARE(bnetByPath.key.appId, QStringLiteral("bnet:fenris"));
    const auto bnetPrefixOnly = InGameGuide::resolveLibraryNoteIdentity(
        db, QStringLiteral("Battle.net"), QStringLiteral(""), QStringLiteral("/bnet/shared-pfx"),
        QStringLiteral("/bnet/shared-pfx"), QStringLiteral("/bnet/shared-pfx"));
    QCOMPARE(bnetPrefixOnly.status, InGameGuide::LibraryNoteResolveResult::Status::NotFound);
    // Verify InGameGuide::gameNoteFor resolves path-based and unique-prefix Lutris, Faugus, and Battle.net notes.
    QVERIFY(q.exec("INSERT INTO game_notes VALUES('Lutris', '', 'lut-42', 'Lutris boss tip', 100)"));
    QVERIFY(q.exec("INSERT INTO game_notes VALUES('Faugus', '', 'faug-7', 'Faugus keybind', 100)"));
    QVERIFY(q.exec("INSERT INTO game_notes VALUES('Battle.net', 'proton', 'bnet:fenris', 'D4 build note', 100)"));
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-steam-verify");
  QCOMPARE(InGameGuide::gameNoteFor(QStringLiteral("Lutris"), QStringLiteral(""),
                                    QStringLiteral("/games/lutris/t"), dbPath),
           QStringLiteral("Lutris boss tip"));
  QCOMPARE(InGameGuide::gameNoteFor(QStringLiteral("Lutris"), QStringLiteral(""),
                                    QStringLiteral("/pfx/lut"), dbPath, QStringLiteral("/pfx/lut"),
                                    QStringLiteral("/pfx/lut")),
           QStringLiteral("Lutris boss tip"));
  QCOMPARE(InGameGuide::gameNoteFor(QStringLiteral("Faugus"), QStringLiteral(""),
                                    QStringLiteral("/games/faugus/run.exe"), dbPath),
           QStringLiteral("Faugus keybind"));
  QCOMPARE(InGameGuide::gameNoteFor(QStringLiteral("Battle.net"), QStringLiteral(""),
                                    QStringLiteral("/bnet/d4"), dbPath, QStringLiteral("/bnet/d4"),
                                    QStringLiteral("/bnet/shared-pfx")),
           QStringLiteral("D4 build note"));

  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-steam-verify-2"));
    QSqlQuery q(db);
    // Seed 20 older ask_history rows for Steam (runner == "") plus 1 row for another game,
    // then trigger a real Ask follow-up via fake codex to prove actual insert + 20-row pruning.
    QVERIFY(q.exec("CREATE TABLE IF NOT EXISTS ask_history ("
                   "id INTEGER PRIMARY KEY AUTOINCREMENT, source TEXT NOT NULL, "
                   "runner TEXT NOT NULL DEFAULT '', app_id TEXT NOT NULL, "
                   "title TEXT NOT NULL DEFAULT '', question TEXT NOT NULL, "
                   "answer TEXT NOT NULL, mode TEXT NOT NULL, created_at INTEGER NOT NULL)"));
    for (int i = 1; i <= 20; ++i) {
      q.prepare("INSERT INTO ask_history(source, runner, app_id, title, question, answer, mode, created_at) "
                "VALUES('Steam', '', '1284210', 'Guild Wars 2', ?, ?, 'next', ?)");
      q.addBindValue(QStringLiteral("Old Q%1").arg(i));
      q.addBindValue(QStringLiteral("Old A%1").arg(i));
      q.addBindValue(100 + i);
      QVERIFY(q.exec());
    }
    QVERIFY(q.exec("INSERT INTO ask_history(source, runner, app_id, title, question, answer, mode, created_at) "
                   "VALUES('Steam', '', '999999', 'Other Game', 'Hi?', 'Hello.', 'next', 100)"));
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-steam-verify-2");

  const auto queryCountReadOnly = [&](const QString& sql) -> int {
    int count = -1;
    const QString conn = QStringLiteral("resident-ro-") +
                         QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
      db.setDatabaseName(dbPath);
      db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=500"));
      if (db.open()) {
        QSqlQuery q(db);
        if (q.exec(sql) && q.next()) count = q.value(0).toInt();
        db.close();
      }
    }
    QSqlDatabase::removeDatabase(conn);
    return count;
  };

  // Trigger a real follow-up answer and verify insert + 20-row rolling cap + newest answer present.
  sendGuide(QStringLiteral("ask"), QJsonObject{{"mode", "followup"}, {"question", "Where is the shrine?"}});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral(
          "SELECT COUNT(*) FROM ask_history WHERE source = 'Steam' AND runner = '' AND app_id = '1284210'")) == 20 &&
          queryCountReadOnly(QStringLiteral(
              "SELECT COUNT(*) FROM ask_history WHERE answer = 'Check the north shrine.'")) == 1 &&
          queryCountReadOnly(QStringLiteral(
              "SELECT COUNT(*) FROM ask_history WHERE question = 'Old Q1'")) == 0,
      5000);

  // Spurious ask-disabled IPC while config.toml still has ask = true must NOT purge ask_history.
  QCOMPARE(sendControl({{"action", "ask-disabled"}}).value("result").toString(),
           QStringLiteral("handled"));
  QCOMPARE(queryCountReadOnly(QStringLiteral(
               "SELECT COUNT(*) FROM ask_history WHERE source = 'Steam' AND runner = '' AND app_id = '1284210'")),
           20);

  sendGuide(QStringLiteral("ask-clear"), {});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral(
          "SELECT COUNT(*) FROM ask_history WHERE source = 'Steam' AND runner = '' AND app_id = '1284210'")) == 0,
      5000);

  // Close Steam guide and verify canonicalized cross-launch-method Ask history for PCSX2:
  // external recorder tuple (PCSX2, "", /roms/sotc.chd) writes under canonical
  // (PCSX2, SCUS-97472, path:/roms/sotc.chd), and Clear from Omakade-launched session removes
  // both canonical and any legacy raw rows.
  const auto closeGuide = [&] {
    sendGuide(QStringLiteral("closed"), {});
    QTRY_VERIFY_WITH_TIMEOUT(!sendControl({{"action", "status"}}).value("opened").toBool(), 5000);
  };

  const auto publishAndSummon = [&](const QJsonArray& sessions, const QString& expectedSource,
                                    QJsonObject* outSummon = nullptr) {
    QFile::remove(summonFile);
    sendControl({{"action", "publish"}, {"sessions", QJsonArray{}}, {"context", QJsonObject{}}});
    sendControl({{"action", "prepare"}});
    QTRY_VERIFY_WITH_TIMEOUT(!sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);
    sendControl({{"action", "publish"}, {"sessions", sessions}, {"context", QJsonObject{}}});
    sendControl({{"action", "prepare"}});
    QTRY_VERIFY_WITH_TIMEOUT(sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);
    QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
             QStringLiteral("handled"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(summonFile), 5000);
    QFile f(summonFile);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto summoned = QJsonDocument::fromJson(f.readAll()).object();
    QCOMPARE(summoned.value("data").toObject().value("game").toObject().value("source").toString(),
             expectedSource);
    const auto bk = summoned.value("backend").toObject();
    guideToken = bk.value("token").toString();
    guideSock.abort();
    guideSock.connectToServer(bk.value("socket").toString());
    QVERIFY(guideSock.waitForConnected(2000));
    sendGuide(QStringLiteral("opened"), {});
    if (outSummon) *outSummon = summoned;
  };

  closeGuide();
  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-pcsx2-seed"));
    QSqlQuery q(db);
    // Close the earlier open Steam play_sessions row so published sessions control active identity.
    QVERIFY(q.exec("UPDATE play_sessions SET ended_at = started_at + 1 WHERE ended_at = 0"));
    QVERIFY(q.exec("INSERT INTO ask_history(source, runner, app_id, title, question, answer, mode, created_at) "
                   "VALUES('PCSX2', '', '/roms/sotc.chd', 'Shadow of the Colossus', 'Legacy Q', 'Legacy A', 'next', 90)"));
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-pcsx2-seed");

  publishAndSummon(QJsonArray{QJsonObject{
      {"pid", game.processId()}, {"procStart", start}, {"source", "PCSX2"},
      {"path", "/roms/sotc.chd"}, {"name", "Shadow of the Colossus"}}}, QStringLiteral("PCSX2"));
  sendGuide(QStringLiteral("ask"), QJsonObject{{"mode", "followup"}, {"question", "Where is colossus 3?"}});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral(
          "SELECT COUNT(*) FROM ask_history WHERE source = 'PCSX2' AND runner = 'SCUS-97472' "
          "AND app_id = 'path:/roms/sotc.chd'")) == 1,
      5000);
  closeGuide();

  // Switch to Omakade-launched PCSX2 identity (serial runner + path: appId) -> verify the
  // previously saved exchange actually loads from ask_history before Clear wipes BOTH canonical
  // and legacy raw rows.
  QJsonObject pcsx2Summon;
  publishAndSummon(QJsonArray{QJsonObject{
      {"pid", game.processId()}, {"procStart", start}, {"source", "PCSX2"},
      {"runner", "SCUS-97472"}, {"appId", "path:/roms/sotc.chd"},
      {"path", "/roms/sotc.chd"}, {"name", "Shadow of the Colossus"}}}, QStringLiteral("PCSX2"),
      &pcsx2Summon);
  QJsonArray loadedTurns;
  QTRY_VERIFY_WITH_TIMEOUT(([&] {
    while (guideSock.bytesAvailable() > 0 || guideSock.waitForReadyRead(50)) {
      for (const QByteArray& line : guideSock.readAll().split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const QJsonObject msg = QJsonDocument::fromJson(line).object();
        const QJsonArray t = msg.value("payload").toObject().value("data").toObject()
                                 .value("ask").toObject().value("turns").toArray();
        if (!t.isEmpty()) loadedTurns = t;
      }
    }
    return loadedTurns.size() >= 2;
  }()), 5000);
  QCOMPARE(loadedTurns.at(0).toObject().value("text").toString(), QStringLiteral("Where is colossus 3?"));
  QCOMPARE(loadedTurns.at(1).toObject().value("text").toString(), QStringLiteral("Check the north shrine."));
  sendGuide(QStringLiteral("ask-clear"), {});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral("SELECT COUNT(*) FROM ask_history WHERE source = 'PCSX2'")) == 0,
      5000);
  closeGuide();

  // Standalone emulator profile (mGBA external recorder) canonicalizes to RetroArch catalog ID,
  // loads when reopened via RetroArch, and Clear wipes both canonical and legacy mGBA raw rows.
  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-mgba-seed"));
    QSqlQuery q(db);
    QVERIFY(q.exec("INSERT INTO ask_history(source, runner, app_id, title, question, answer, mode, created_at) "
                   "VALUES('mGBA', '', '/roms/gba/minish.gba', 'The Minish Cap', 'Old GBA Q', 'Old GBA A', 'next', 80)"));
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-mgba-seed");
  publishAndSummon(QJsonArray{QJsonObject{
      {"pid", game.processId()}, {"procStart", start}, {"source", "mGBA"},
      {"path", "/roms/gba/minish.gba"}, {"name", "The Minish Cap"}}}, QStringLiteral("mGBA"));
  sendGuide(QStringLiteral("ask"), QJsonObject{{"mode", "followup"}, {"question", "Where is the wind element?"}});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral(
          "SELECT COUNT(*) FROM ask_history WHERE source = 'RetroArch' AND runner = '' "
          "AND app_id = 'ra-minish'")) == 1,
      5000);
  closeGuide();
  publishAndSummon(QJsonArray{QJsonObject{
      {"pid", game.processId()}, {"procStart", start}, {"source", "RetroArch"},
      {"appId", "ra-minish"}, {"path", "/roms/gba/minish.gba"},
      {"name", "The Minish Cap"}}}, QStringLiteral("RetroArch"));
  sendGuide(QStringLiteral("ask-clear"), {});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral(
          "SELECT COUNT(*) FROM ask_history WHERE source IN ('RetroArch', 'mGBA')")) == 0,
      5000);

  // Populate an active conversation, then switch to a window-only session (Xbox Cloud Gaming)
  // while the native game PID is STILL alive -> Ask must be cleared and absent from payload.
  sendGuide(QStringLiteral("ask"), QJsonObject{{"mode", "followup"}, {"question", "Next weak point?"}});
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral("SELECT COUNT(*) FROM ask_history WHERE source = 'RetroArch'")) == 1,
      5000);
  closeGuide();

  const auto cloudActive = QJsonDocument(QJsonObject{
                               {"pid", ::getpid()},
                               {"address", "0x888"},
                               {"class", "chrome-www.xbox.com__en-US_play-Default"},
                               {"mapped", true},
                               {"title", "Xbox Cloud Gaming"}})
                               .toJson(QJsonDocument::Compact);
  const auto cloudClients = QJsonDocument(QJsonArray{
                                QJsonObject{{"pid", game.processId()}, {"address", "0x777"}, {"monitor", 0}},
                                QJsonObject{{"pid", ::getpid()},
                                            {"address", "0x888"},
                                            {"class", "chrome-www.xbox.com__en-US_play-Default"},
                                            {"mapped", true},
                                            {"title", "Xbox Cloud Gaming"},
                                            {"monitor", 0}}})
                                .toJson(QJsonDocument::Compact);
  QVERIFY(write(activeFile, cloudActive));
  QVERIFY(write(clientsFile, cloudClients));
  QJsonObject cloudSummon;
  publishAndSummon(QJsonArray{QJsonObject{
      {"source", "Xbox Cloud Gaming"}, {"kind", "window"}, {"address", "0x888"},
      {"name", "Halo Infinite"}}}, QStringLiteral("Xbox Cloud Gaming"), &cloudSummon);
  QVERIFY(!cloudSummon.value("data").toObject().contains("ask"));
  closeGuide();

  // Restore native game window and verify completion/queued-write consent re-check:
  // wait until the fake codex process has genuinely started, flip config.toml to ask = false
  // WITHOUT sending ask-disabled first so the agent actually finishes its reply, wait for the
  // process to finish (codex-done), and verify AskService::finish / queued write discarded the
  // answer and purged ask_history (0 rows written).
  QVERIFY(write(activeFile, active));
  QVERIFY(write(clientsFile, clients));
  QFile::remove(codexStartedFlag);
  QFile::remove(codexDoneFlag);
  QVERIFY(write(codexDelayFlag, "1"));
  publishAndSummon(QJsonArray{QJsonObject{
      {"pid", game.processId()}, {"procStart", start}, {"source", "Steam"},
      {"path", "1284210"}, {"name", "Guild Wars 2"}}}, QStringLiteral("Steam"));
  sendGuide(QStringLiteral("ask"), QJsonObject{{"mode", "followup"}, {"question", "Mid-flight disable?"}});
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(codexStartedFlag), 5000);
  QVERIFY(write(config + "/omakade/config.toml", "ask = false\n"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(codexDoneFlag), 5000);
  QTest::qWait(300);
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral("SELECT COUNT(*) FROM ask_history")) == 0, 5000);
  closeGuide();
  QFile::remove(codexDelayFlag);

  // 3. When no game is running, guideOnly: true returns "no-game" (never "fallback").
  // Also verify guideOnly stale-cache reconcile: while cached as no-game (empty active/clients),
  // restore the live game in Hyprland without calling prepare and confirm guideOnly reconciles
  // and summons the guide.
  QVERIFY(write(activeFile, "{}"));
  QVERIFY(write(clientsFile, "[]"));
  sendControl({{"action", "publish"}, {"sessions", QJsonArray{}}, {"context", QJsonObject{}}});
  sendControl({{"action", "prepare"}});
  QTRY_VERIFY_WITH_TIMEOUT(!sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);
  QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
           QStringLiteral("no-game"));
  QVERIFY(!QFileInfo::exists(fallbackLog));

  // Re-expose the live game in Hyprland (via open play_sessions row) WITHOUT calling prepare or
  // publish; guideOnly: true must reconcile the stale no-game cache and summon the guide immediately.
  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-reconcile-seed"));
    QVERIFY(SessionDatabase::beginSession(db, "1284210", "Steam",
                                          QDateTime::currentSecsSinceEpoch(), game.processId(), start) > 0);
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-reconcile-seed");
  QFile::remove(summonFile);
  QVERIFY(write(activeFile, active));
  QVERIFY(write(clientsFile, clients));
  QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
           QStringLiteral("handled"));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(summonFile), 5000);
  {
    QFile f(summonFile);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto bk = QJsonDocument::fromJson(f.readAll()).object().value("backend").toObject();
    guideToken = bk.value("token").toString();
    guideSock.abort();
    guideSock.connectToServer(bk.value("socket").toString());
    QVERIFY(guideSock.waitForConnected(2000));
    sendGuide(QStringLiteral("opened"), {});
    closeGuide();
  }

  // Stop the game and verify guideOnly returns "no-game" cleanly.
  game.kill();
  game.waitForFinished();
  sendControl({{"action", "prepare"}});
  QTRY_VERIFY_WITH_TIMEOUT(!sendControl({{"action", "status"}}).value("hasGame").toBool(), 5000);
  QCOMPARE(sendControl({{"action", "toggle"}, {"guideOnly", true}}).value("result").toString(),
           QStringLiteral("no-game"));
  QVERIFY(!QFileInfo::exists(fallbackLog));

  // 4. Disabled startup reconciliation: seed ask_history while daemon is stopped and Ask is off,
  // restart daemon, and verify startup automatically purges ask_history.
  daemon.kill();
  daemon.waitForFinished();
  {
    QSqlDatabase db;
    QVERIFY(SessionDatabase::open(db, dbPath, "resident-startup-purge-seed"));
    QSqlQuery q(db);
    QVERIFY(q.exec("INSERT INTO ask_history(source, runner, app_id, title, question, answer, mode, created_at) "
                   "VALUES('Steam', '', '1284210', 'Guild Wars 2', 'Leftover?', 'Should purge.', 'next', 100)"));
    db.close();
  }
  QSqlDatabase::removeDatabase("resident-startup-purge-seed");
  QProcess daemon2;
  daemon2.setProcessEnvironment(env);
  daemon2.start(QStringLiteral(OMAKADE_SESSIOND), {"--guide-only"});
  QVERIFY(daemon2.waitForStarted());
  const auto cleanupDaemon2 = qScopeGuard([&] { daemon2.kill(); daemon2.waitForFinished(); });
  QTRY_VERIFY_WITH_TIMEOUT(
      queryCountReadOnly(QStringLiteral("SELECT COUNT(*) FROM ask_history")) == 0, 5000);
}

#include "ResidentGuideTests.moc"
