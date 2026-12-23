#include "guide/PauseSafety.h"
#include "guide/PlayModes.h"
#include "launch/GameLauncher.h"
#include "tracking/ProcFs.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <csignal>
#include <cstring>

using PauseSafety::PlayMode;

namespace {
class Reply final : public QNetworkReply {
public:
  Reply(const QNetworkRequest& request, QByteArray body, int status, QObject* parent)
      : QNetworkReply(parent), m_body(std::move(body)) {
    setRequest(request); setUrl(request.url());
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
    open(QIODevice::ReadOnly);
    QTimer::singleShot(0, this, [this] { emit readyRead(); if (!isFinished()) { setFinished(true); emit finished(); } });
  }
  void abort() override { setError(OperationCanceledError, "Canceled"); setFinished(true); emit finished(); }
  qint64 bytesAvailable() const override { return m_body.size() - m_offset + QNetworkReply::bytesAvailable(); }
protected:
  qint64 readData(char* data, qint64 max) override {
    const auto count = qMin(max, qint64(m_body.size()) - m_offset);
    if (!count) return -1;
    std::memcpy(data, m_body.constData() + m_offset, count); m_offset += count;
    return count;
  }
private:
  QByteArray m_body;
  qint64 m_offset = 0;
};

class Network final : public QNetworkAccessManager {
public:
  QByteArray body;
  int status = 200;
  QList<QUrl> asked;
protected:
  QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
    asked.append(request.url());
    return new Reply(request, body, status, this);
  }
};

QByteArray steam(const QList<QPair<int, QString>>& categories, const QStringList& genres = {}) {
  QJsonArray list, kinds;
  for (const auto& [id, name] : categories) list.append(QJsonObject{{"id", id}, {"description", name}});
  for (const auto& name : genres) kinds.append(QJsonObject{{"description", name}});
  return QJsonDocument(QJsonObject{{"42", QJsonObject{{"success", true},
      {"data", QJsonObject{{"categories", list}, {"genres", kinds}}}}}}).toJson();
}

// Runs Python that holds a socket open, and waits until it says it is ready.
bool hold(QProcess& process, const QString& program, const QString& script) {
  process.start(program, {"-c", script + "\nprint('ready', flush=True)\nimport time; time.sleep(60)"});
  return process.waitForStarted() && process.waitForReadyRead(10000);
}
} // namespace

class PauseSafetyTests final : public QObject {
  Q_OBJECT
private slots:
  void classify_data();
  void classify();
  void emulatorListMatchesTheLauncher();
  void storeAnswers();
  void playConnections_data();
  void playConnections();
  void liveConnections();
  void wineServerSocketsCount();
  void lookups();
  void answersAreCached();
};

void PauseSafetyTests::classify_data() {
  QTest::addColumn<QVariantMap>("session"); QTest::addColumn<QVariantMap>("metadata"); QTest::addColumn<int>("mode");
  const auto row = [](const char* name, const QString& source, const QVariantMap& metadata, PlayMode mode) {
    QTest::newRow(name) << QVariantMap{{"source", source}, {"path", "1"}} << metadata << int(mode);
  };
  const auto modes = [](const QStringList& names) { return QVariantMap{{"gameModes", names}}; };
  row("single player only", "Steam", modes({"Single player"}), PlayMode::SinglePlayer);
  row("single player only, any launcher", "Lutris", modes({"Single player"}), PlayMode::SinglePlayer);
  // Risk of Rain 2 and Hearts of Iron IV are both of these at once.
  row("solo and online", "Steam", modes({"Single player", "Multiplayer", "Co-operative"}), PlayMode::Multiplayer);
  row("solo and co-op", "Epic Games", modes({"Single player", "Co-operative"}), PlayMode::Multiplayer);
  // Local play is not proof of offline play: Isaac gained online co-op long after release.
  row("solo and split screen", "Heroic", modes({"Single player", "Split screen"}), PlayMode::Multiplayer);
  row("mmo", "Steam", modes({"Massively Multiplayer Online (MMO)"}), PlayMode::Multiplayer);
  row("battle royale", "Steam", modes({"Battle Royale"}), PlayMode::Multiplayer);
  row("brand new game", "Steam", {}, PlayMode::Unknown);
  row("added by hand", "Manual", {{"title", "Something"}}, PlayMode::Unknown);
  row("native port", "Ports", {}, PlayMode::Unknown);
  row("Minecraft", "Minecraft", {}, PlayMode::Unknown);
  row("Battle.net", "Battle.net", modes({"Single player"}), PlayMode::Multiplayer);
  row("anti-cheat", "Xodus Nexus", {{"online", true}, {"gameModes", QStringList{"Single player"}}}, PlayMode::Multiplayer);
  row("tagged by the user", "Steam", {{"tags", QStringList{" Online "}}, {"gameModes", QStringList{"Single player"}}}, PlayMode::Multiplayer);
  row("mmo genre", "Steam", {{"genres", QStringList{"Massively Multiplayer"}}, {"gameModes", QStringList{"Single player"}}}, PlayMode::Multiplayer);
  row("mmo in the summary", "Steam", {{"summary", "Final Fantasy XIV is an MMORPG set in Eorzea."}}, PlayMode::Multiplayer);
  row("about an mmo", "Steam", {{"summary", "A 2D Action RPG set in a fictional MMORPG."}, {"gameModes", QStringList{"Single player"}}}, PlayMode::SinglePlayer);
  row("emulated two-player game", "RetroArch", modes({"Single player", "Multiplayer"}), PlayMode::SinglePlayer);
  row("emulated game tagged online", "Dolphin", {{"tags", QStringList{"online"}}}, PlayMode::Multiplayer);
}
void PauseSafetyTests::classify() {
  QFETCH(QVariantMap, session); QFETCH(QVariantMap, metadata); QFETCH(int, mode);
  QCOMPARE(int(PauseSafety::classify(session, metadata)), mode);
}

void PauseSafetyTests::emulatorListMatchesTheLauncher() {
  for (const char* source : {"RetroArch", "PCSX2", "RPCS3", "PPSSPP", "Ryujinx", "Cemu", "melonDS", "Dolphin", "shadPS4", "RomM"}) {
    QVERIFY2(GameLauncher::isEmulatorSourceName(source), source);
    QVERIFY2(PauseSafety::isEmulator(source), source);
  }
  for (const char* source : {"Steam", "Heroic", "Manual", "Ports", "Minecraft", "Battle.net", "Epic Games", "Lutris", "Bottles", ""})
    QVERIFY2(!PauseSafety::isEmulator(source), source);
}

void PauseSafetyTests::storeAnswers() {
  using namespace PauseSafety;
  QCOMPARE(fromSteam(steam({{2, "Single-player"}, {22, "Steam Achievements"}, {62, "Family Sharing"}, {13, "Captions available"}, {14, "Commentary available"}}), "42"), PlayMode::SinglePlayer);
  QCOMPARE(fromSteam(steam({{2, "Single-player"}, {1, "Multi-player"}, {38, "Online Co-op"}}), "42"), PlayMode::Multiplayer);
  QCOMPARE(fromSteam(steam({{2, "Single-player"}, {24, "Shared/Split Screen"}}), "42"), PlayMode::Multiplayer);
  QCOMPARE(fromSteam(steam({{2, "Single-player"}, {8, "Valve Anti-Cheat enabled"}}), "42"), PlayMode::Multiplayer);
  // Ids do not depend on the language, and a category added later counts by its name.
  QCOMPARE(fromSteam(steam({{2, "Einzelspieler"}, {38, "Online-Koop"}}), "42"), PlayMode::Multiplayer);
  QCOMPARE(fromSteam(steam({{2, "Single-player"}, {999, "Asynchronous Multiplayer"}}), "42"), PlayMode::Multiplayer);
  QCOMPARE(fromSteam(steam({{2, "Single-player"}}, {"RPG", "Massively Multiplayer"}), "42"), PlayMode::Multiplayer);
  QCOMPARE(fromSteam(steam({{22, "Steam Achievements"}}), "42"), PlayMode::Unknown);
  QCOMPARE(fromSteam(steam({{2, "Single-player"}}), "43"), PlayMode::Unknown);
  QCOMPARE(fromSteam(R"({"42":{"success":false}})", "42"), PlayMode::Unknown);
  QCOMPARE(fromSteam("<html>", "42"), PlayMode::Unknown);

  const auto gog = [](const QByteArray& features) { return "{\"_embedded\":{\"features\":[" + features + "]}}"; };
  QCOMPARE(fromGog(gog(R"({"id":"single","name":"Single-player"},{"id":"overlay","name":"Overlay"})")), PlayMode::SinglePlayer);
  QCOMPARE(fromGog(gog(R"({"id":"single","name":"Single-player"},{"id":"coop","name":"Co-op"})")), PlayMode::Multiplayer);
  QCOMPARE(fromGog(gog(R"({"id":"cloud_saves","name":"Cloud saves"})")), PlayMode::Unknown);
  QCOMPARE(fromGog("{}"), PlayMode::Unknown);

  const auto xbox = [](const QByteArray& names) {
    return R"({"Products":[{"ProductId":"9PP5G1F0C2B6","Properties":{"Attributes":[)" + names + "]}}]}"; };
  QCOMPARE(fromXbox(xbox(R"({"Name":"SinglePlayer"},{"Name":"XblAchievements"},{"Name":"XboxLive"})"), "9pp5g1f0c2b6"), PlayMode::SinglePlayer);
  QCOMPARE(fromXbox(xbox(R"({"Name":"XblOnlineCoop"},{"Name":"SinglePlayer"})"), "9PP5G1F0C2B6"), PlayMode::Multiplayer);
  QCOMPARE(fromXbox(xbox(R"({"Name":"XblLocalMultiPlayer"},{"Name":"SinglePlayer"})"), "9PP5G1F0C2B6"), PlayMode::Multiplayer);
  QCOMPARE(fromXbox(xbox(R"({"Name":"SinglePlayer"})"), "9MZ11KT5KLP6"), PlayMode::Unknown);

  QCOMPARE(combine(PlayMode::SinglePlayer, PlayMode::Multiplayer), PlayMode::Multiplayer);
  QCOMPARE(combine(PlayMode::Unknown, PlayMode::SinglePlayer), PlayMode::SinglePlayer);
  QCOMPARE(combine(PlayMode::Unknown, PlayMode::Unknown), PlayMode::Unknown);
}

void PauseSafetyTests::playConnections_data() {
  QTest::addColumn<bool>("udp"); QTest::addColumn<int>("state"); QTest::addColumn<QString>("local"); QTest::addColumn<int>("localPort");
  QTest::addColumn<QString>("remote"); QTest::addColumn<int>("remotePort"); QTest::addColumn<bool>("play");
  const QString lan = "0501A8C0", any = "00000000", host = "01010101", self = "0100007F";
  QTest::newRow("game server over tcp") << false << 1 << lan << 40000 << host << 3724 << true;
  QTest::newRow("still connecting") << false << 2 << lan << 40000 << host << 3724 << true;
  QTest::newRow("web request") << false << 1 << lan << 40000 << host << 443 << false;
  QTest::newRow("closed") << false << 8 << lan << 40000 << host << 3724 << false;
  QTest::newRow("listening, nobody on it") << false << 10 << any << 55435 << any << 0 << false;
  QTest::newRow("this computer") << false << 1 << self << 40000 << self << 27060 << false;
  QTest::newRow("this computer over ipv6") << false << 1 << "00000000000000000000000001000000" << 40000 << "00000000000000000000000001000000" << 27060 << false;
  QTest::newRow("this computer, ipv4 in ipv6") << false << 1 << "0000000000000000FFFF00000100007F" << 40000 << "0000000000000000FFFF00000100007F" << 27060 << false;
  QTest::newRow("game socket") << true << 7 << any << 27015 << any << 0 << true;
  QTest::newRow("game socket over ipv6") << true << 7 << QString(32, '0') << 27015 << QString(32, '0') << 0 << true;
  QTest::newRow("connected to a player") << true << 1 << lan << 40000 << host << 27015 << true;
  QTest::newRow("name lookup") << true << 1 << lan << 40000 << host << 53 << false;
  QTest::newRow("web request over quic") << true << 1 << lan << 40000 << host << 443 << false;
  QTest::newRow("device discovery") << true << 7 << any << 5353 << any << 0 << false;
  QTest::newRow("local only") << true << 7 << self << 26760 << any << 0 << false;
}
void PauseSafetyTests::playConnections() {
  QFETCH(bool, udp); QFETCH(int, state); QFETCH(QString, local); QFETCH(int, localPort);
  QFETCH(QString, remote); QFETCH(int, remotePort); QFETCH(bool, play);
  QCOMPARE(PauseSafety::isPlayConnection({udp, state, local, remote, localPort, remotePort}), play);
}

void PauseSafetyTests::liveConnections() {
  const QString python = QStandardPaths::findExecutable("python3"); QVERIFY(!python.isEmpty());
  QProcess offline, local, online, parent;
  QVERIFY(hold(offline, python, ""));
  QVERIFY(!PauseSafety::connectedNow(offline.processId()));
  QVERIFY(hold(local, python, "import socket\ns=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(('127.0.0.1',0))\n"
                              "l=socket.socket(); l.bind(('127.0.0.1',0)); l.listen(); c=socket.create_connection(l.getsockname())"));
  QVERIFY(!PauseSafety::connectedNow(local.processId()));
  QVERIFY(hold(online, python, "import socket\ns=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(('0.0.0.0',0))"));
  QVERIFY(PauseSafety::connectedNow(online.processId()));
  // A launcher script whose child is the game.
  QVERIFY(hold(parent, python, "import subprocess,sys\np=subprocess.Popen([sys.executable,'-c',"
      "\"import socket,time;s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.bind(('0.0.0.0',0));print(1,flush=True);time.sleep(60)\"],stdout=subprocess.PIPE)\n"
      "p.stdout.readline()"));
  QVERIFY(PauseSafety::connectedNow(parent.processId()));
  // The sleeping grandchild would outlive its parent.
  for (const auto& process : ProcFs::listProcesses()) if (process.parentPid == parent.processId()) QVERIFY(ProcFs::sendSignal(process.pid, SIGTERM));
  for (auto* process : {&offline, &local, &online, &parent}) { process->kill(); process->waitForFinished(); }
}

void PauseSafetyTests::wineServerSocketsCount() {
  // Wine opens a Windows game's sockets in its server, outside the game's process tree.
  const QString python = QStandardPaths::findExecutable("python3"); QVERIFY(!python.isEmpty());
  QTemporaryDir dir; QVERIFY(dir.isValid());
  QVERIFY(QDir(dir.path()).mkpath("pfx")); QVERIFY(QDir(dir.path()).mkpath("other"));
  QVERIFY(QFile::link(dir.filePath("pfx"), dir.filePath("link")));
  // The process takes its name from the link it is started through.
  QVERIFY(QFile::link(python, dir.filePath("wineserver")));
  const auto with = [](const QString& prefix) {
    auto environment = QProcessEnvironment::systemEnvironment(); environment.insert("WINEPREFIX", prefix); return environment; };
  QProcess game, elsewhere, server;
  game.setProcessEnvironment(with(dir.filePath("link"))); QVERIFY(hold(game, python, ""));
  elsewhere.setProcessEnvironment(with(dir.filePath("other"))); QVERIFY(hold(elsewhere, python, ""));
  QVERIFY(!PauseSafety::connectedNow(game.processId()));
  server.setProcessEnvironment(with(dir.filePath("pfx")));
  QVERIFY(hold(server, dir.filePath("wineserver"), "import socket\ns=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(('0.0.0.0',0))"));
  QVERIFY(PauseSafety::connectedNow(game.processId()));
  QVERIFY(!PauseSafety::connectedNow(elsewhere.processId()));
  for (auto* process : {&game, &elsewhere, &server}) { process->kill(); process->waitForFinished(); }
}

void PauseSafetyTests::lookups() {
  const auto key = [](const QVariantMap& session, const QVariantMap& metadata) { return PlayModes::lookupFor(session, metadata).key(); };
  QCOMPARE(key({{"source", "Steam"}, {"path", "1030300"}}, {}), "steam:1030300");
  QCOMPARE(key({{"source", "Steam"}, {"path", "/games/x"}}, {{"appId", "1030300"}}), "steam:1030300");
  QCOMPARE(key({{"source", "Heroic"}}, {{"appId", "1207664643"}, {"runner", "gog"}}), "gog:1207664643");
  QCOMPARE(key({{"source", "GOG"}, {"appId", "1207664643"}}, {}), "gog:1207664643");
  QCOMPARE(key({{"source", "Xodus Nexus"}}, {{"storeId", "9pp5g1f0c2b6"}}), "xbox:9PP5G1F0C2B6");
  // Nothing is sent for a shortcut, a folder, or a store that has no list.
  QCOMPARE(key({{"source", "Steam"}, {"path", "15312706796416204800"}}, {}), QString{});
  QCOMPARE(key({{"source", "Steam"}, {"path", "/home/me/Secret"}}, {}), QString{});
  QCOMPARE(key({{"source", "Heroic"}}, {{"appId", "42"}, {"runner", "legendary"}}), QString{});
  QCOMPARE(key({{"source", "Manual"}, {"path", "42"}}, {{"appId", "42"}}), QString{});
  QCOMPARE(key({{"source", "Xodus Nexus"}}, {{"storeId", "not/an id"}}), QString{});
}

void PauseSafetyTests::answersAreCached() {
  QTemporaryDir dir; const QString path = dir.filePath("cache/play-modes.json");
  const auto game = PlayModes::lookupFor({{"source", "Steam"}, {"path", "42"}}, {});
  Network network; PlayModes modes(path, &network); QSignalSpy changed(&modes, &PlayModes::changed);
  QCOMPARE(modes.cached(game), PlayMode::Unknown);
  // A failure is not an answer, and is not asked again at once.
  network.status = 500; network.body = "{}"; modes.request(game); modes.request(game);
  QTRY_COMPARE(network.asked.size(), 1); QTest::qWait(20); modes.request(game);
  QCOMPARE(network.asked.size(), 1); QCOMPARE(changed.count(), 0); QVERIFY(!QFile::exists(path));

  Network working; working.body = steam({{2, "Single-player"}});
  PlayModes fresh(path, &working); QSignalSpy answered(&fresh, &PlayModes::changed);
  fresh.request(game); QTRY_COMPARE(answered.count(), 1);
  QCOMPARE(fresh.cached(game), PlayMode::SinglePlayer);
  QCOMPARE(working.asked.first().host(), "store.steampowered.com");
  fresh.request(game); QCOMPARE(working.asked.size(), 1);
  QCOMPARE(PlayModes(path, &working).cached(game), PlayMode::SinglePlayer);

  // A week later the game is asked about again. Multiplayer added since is noticed, and a
  // store that no longer answers for it leaves the last answer alone.
  const auto age = [&path] {
    QFile file(path); QVERIFY(file.open(QIODevice::ReadWrite));
    auto cache = QJsonDocument::fromJson(file.readAll()).object(); auto entry = cache.value("steam:42").toObject();
    entry.insert("fetched", QDateTime::currentSecsSinceEpoch() - 8 * 86400); cache.insert("steam:42", entry);
    file.resize(0); file.write(QJsonDocument(cache).toJson()); };
  age(); working.body = R"({"42":{"success":false}})";
  PlayModes gone(path, &working); QSignalSpy goneSpy(&gone, &PlayModes::changed);
  gone.request(game); QTRY_COMPARE(goneSpy.count(), 1); QCOMPARE(gone.cached(game), PlayMode::SinglePlayer);
  age(); working.body = steam({{2, "Single-player"}, {38, "Online Co-op"}});
  PlayModes updated(path, &working); QSignalSpy updatedSpy(&updated, &PlayModes::changed);
  updated.request(game); QTRY_COMPARE(updatedSpy.count(), 1); QCOMPARE(updated.cached(game), PlayMode::Multiplayer);
}

QTEST_GUILESS_MAIN(PauseSafetyTests)
#include "PauseSafetyTests.moc"
