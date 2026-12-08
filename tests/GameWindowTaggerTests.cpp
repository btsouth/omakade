#include "tracking/GameWindowTagger.h"
#include "tracking/ProcFs.h"

#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

namespace {

ProcessSnapshot process(qint64 pid, qint64 procStart, qint64 parent, const QString& comm = "game") {
  ProcessSnapshot snapshot;
  snapshot.pid = pid;
  snapshot.procStart = procStart;
  snapshot.parentPid = parent;
  snapshot.comm = comm;
  snapshot.exePath = QStringLiteral("/opt/") + comm;
  return snapshot;
}

QByteArray client(const QString& address, qint64 pid, const QString& tags = {}, int focus = 3,
                  bool mapped = true) {
  return QStringLiteral(R"({"address":"%1","pid":%2,"mapped":%3,"tags":[%4],"focusHistoryID":%5})")
      .arg(address, QString::number(pid), mapped ? "true" : "false", tags, QString::number(focus))
      .toUtf8();
}

QStringList addresses(const QVector<GameWindowTagger::Target>& targets) {
  QStringList list;
  for (const auto& target : targets)
    list.append(target.address);
  return list;
}

void write(const QString& path, const QByteArray& data) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write(data);
}

// A hyprctl on PATH that answers from files and records every call, one per line.
class FakeHyprctl {
public:
  FakeHyprctl() {
    const QString script = QStringLiteral(R"(#!/bin/sh
printf '%s|' "$@" >> '%1/calls'; printf '\n' >> '%1/calls'
case "$1 $2" in
  "eval return 1") cat '%1/available' ;;
  "-j clients") [ -e '%1/stalled' ] && exit 1; cat '%1/clients' ;;
  "-j activewindow") cat '%1/active' ;;
  eval*) cat '%1/eval' ;;
esac
)")
                               .arg(dir.path());
    write(dir.filePath("hyprctl"), script.toUtf8());
    QFile::setPermissions(dir.filePath("hyprctl"),
                          QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    write(dir.filePath("available"), "ok\n");
    write(dir.filePath("eval"), "ok\n");
    write(dir.filePath("active"), "{}");
    write(dir.filePath("clients"), "[]");
    write(dir.filePath("calls"), {});
    oldPath = qgetenv("PATH");
    hadSignature = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    oldSignature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
    oldRuntime = qgetenv("XDG_RUNTIME_DIR");
    qputenv("PATH", (dir.path() + QLatin1Char(':')).toUtf8() + oldPath);
    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "fixture");
    // No event socket here, so only explicit scans read the windows.
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
  }
  ~FakeHyprctl() {
    qputenv("PATH", oldPath);
    qputenv("XDG_RUNTIME_DIR", oldRuntime);
    if (hadSignature)
      qputenv("HYPRLAND_INSTANCE_SIGNATURE", oldSignature);
    else
      qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
  }
  void set(const QString& name, const QByteArray& data) { write(dir.filePath(name), data); }
  QStringList calls() const {
    QFile file(dir.filePath("calls"));
    if (!file.open(QIODevice::ReadOnly))
      return {};
    return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  }
  int count(const QString& prefix) const {
    int n = 0;
    for (const auto& call : calls())
      n += call.startsWith(prefix) ? 1 : 0;
    return n;
  }

  QTemporaryDir dir;

private:
  QByteArray oldPath, oldSignature, oldRuntime;
  bool hadSignature = false;
};

// A real child process a fake window can belong to.
struct Child {
  QProcess process;
  qint64 procStart = -1;
  Child() {
    process.start(QStringLiteral("sleep"), {QStringLiteral("60")});
    process.waitForStarted();
    for (const auto& snapshot : ProcFs::listProcesses())
      if (snapshot.pid == process.processId())
        procStart = snapshot.procStart;
  }
  ~Child() {
    process.kill();
    process.waitForFinished();
  }
  QVariantList games(const QString& source = QStringLiteral("Dolphin")) const {
    return {
        QVariantMap{{"source", source}, {"pid", process.processId()}, {"procStart", procStart}}};
  }
};

} // namespace

class GameWindowTaggerTests : public QObject {
  Q_OBJECT

private slots:
  void launcherSourcesAreNotTagged() {
    for (const char* source :
         {"Dolphin", "PCSX2", "Manual", "Ports", "Xenia", "Lichii", "GOG", "Battle.net", "shadPS4"})
      QVERIFY2(GameWindowTagger::taggedSource(QString::fromLatin1(source)), source);
    for (const char* source : {"Steam", "Heroic", "lutris", "Faugus", "Xodus Nexus", "Demo", ""})
      QVERIFY2(!GameWindowTagger::taggedSource(QString::fromLatin1(source)), source);
    const QVariantList games{QVariantMap{{"source", "Heroic"}, {"pid", 40}, {"procStart", 1}},
                             QVariantMap{{"source", "PCSX2"}, {"pid", 41}, {"procStart", 2}},
                             QVariantMap{{"source", "Manual"}, {"pid", 42}}};
    const auto tracked = GameWindowTagger::trackedForTagging(games);
    QCOMPARE(tracked.size(), 1);
    QCOMPARE(tracked.first().pid, 41);
  }

  void matcherFindsOnlyUntaggedWindowsOfTrackedGames() {
    const QVector<GameWindowTagger::Tracked> tracked{{100, 7}, {300, 9}};
    const QVector<ProcessSnapshot> processes{
        process(100, 7, 1),            // the tracked game
        process(101, 8, 100),          // its child, such as the emulator it exec'd
        process(102, 8, 100, "steam"), // a launcher it started
        process(200, 5, 1),            // something else
        process(300, 10, 1),           // a reused pid: tracked with start 9
        process(400, 3, 1),            // Omakade itself
        process(401, 4, 100),
    };
    const QByteArray json =
        "[" + client("0xa1", 100, {}, 0) + "," + client("0xa2", 101) + "," + client("0xa3", 102) +
        "," + client("0xa4", 200) + "," + client("0xa5", 300) + "," + client("0xa6", 400) + "," +
        client("0xa7", 100, R"("game")") + "," + client("0xa8", 101, R"("fullscreen","game*")") +
        "," + client("0xa9", 101, {}, 3, false) + "," + client("nope", 100) + "," +
        client("0xaa", 401) + "," + client("0xab", 999) + "]";
    const auto targets =
        GameWindowTagger::windowsToTag(json, tracked, processes, 400, {QStringLiteral("0xaa")});
    QCOMPARE(addresses(targets), (QStringList{"0xa1", "0xa2"}));
    QVERIFY(targets.at(0).active);
    QVERIFY(!targets.at(1).active);
    QVERIFY(GameWindowTagger::windowsToTag(json, {}, processes, 400, {}).isEmpty());
    // Omakade's own windows are never tagged, wherever it runs from.
    QCOMPARE(addresses(GameWindowTagger::windowsToTag(json, tracked, processes, 101, {"0xaa"})),
             QStringList{"0xa1"});
    QVERIFY(GameWindowTagger::windowsToTag("{", tracked, processes, 400, {}).isEmpty());
  }

  void dispatchStrings() {
    QCOMPARE(
        GameWindowTagger::tagScript("0x5f1a"),
        QStringLiteral(
            R"(hl.dispatch(hl.dsp.window.tag({ tag = "+game", window = "address:0x5f1a" })))"));
    QCOMPARE(GameWindowTagger::focusScript("0x5f1a"),
             QStringLiteral(R"(hl.dispatch(hl.dsp.focus({ window = "address:0x5f1a" })))"));
  }

  void tagsEachWindowOnceAndRefocusesTheActiveOne() {
    FakeHyprctl hyprctl;
    Child child;
    QVERIFY(child.procStart >= 0);
    const qint64 pid = child.process.processId();
    hyprctl.set("clients", "[" + client("0xc1", pid, {}, 0) + "," + client("0xc2", 1) + "]");
    hyprctl.set("active", R"({"address":"0xc1"})");
    GameWindowTagger tagger([&child] { return child.games(); });
    tagger.gamesChanged();
    tagger.scan();
    const QString tag = "eval|" + GameWindowTagger::tagScript("0xc1") + "|";
    const QString focus = "eval|" + GameWindowTagger::focusScript("0xc1") + "|";
    QCOMPARE(hyprctl.count("eval|return 1|"), 1);
    QCOMPARE(hyprctl.calls().count(tag), 1);
    QCOMPARE(hyprctl.calls().count(focus), 1);
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.window.tag"), 1);
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.focus"), 1);
  }

  void neverFocusesAnotherWindow() {
    FakeHyprctl hyprctl;
    Child child;
    hyprctl.set("clients", "[" + client("0xd1", child.process.processId(), {}, 0) + "]");
    // Focus moved between reading the windows and tagging.
    hyprctl.set("active", R"({"address":"0xd9"})");
    GameWindowTagger tagger([&child] { return child.games(); });
    tagger.gamesChanged();
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.window.tag"), 1);
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.focus"), 0);
  }

  void nothingRunsWithoutLuaHyprland() {
    FakeHyprctl hyprctl;
    Child child;
    hyprctl.set("available", "error\n");
    hyprctl.set("clients", "[" + client("0xe1", child.process.processId(), {}, 0) + "]");
    GameWindowTagger tagger([&child] { return child.games(); });
    tagger.gamesChanged();
    tagger.scan();
    QCOMPARE(hyprctl.calls(), QStringList{"eval|return 1|"});
  }

  void launcherGamesAreLeftAlone() {
    FakeHyprctl hyprctl;
    Child child;
    hyprctl.set("clients", "[" + client("0xf1", child.process.processId(), {}, 0) + "]");
    GameWindowTagger tagger([&child] { return child.games(QStringLiteral("Heroic")); });
    tagger.gamesChanged();
    tagger.scan();
    QVERIFY(hyprctl.calls().isEmpty());
  }

  void failedTagIsRetriedThreeTimes() {
    FakeHyprctl hyprctl;
    Child child;
    hyprctl.set("eval", "error\n");
    hyprctl.set("clients", "[" + client("0xb1", child.process.processId()) + "]");
    GameWindowTagger tagger([&child] { return child.games(); });
    tagger.gamesChanged();
    for (int i = 0; i < 6; ++i)
      tagger.scan();
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.window.tag"), 4);
  }

  void stalledReadKeepsTaggedWindows() {
    FakeHyprctl hyprctl;
    Child child;
    hyprctl.set("clients", "[" + client("0xb5", child.process.processId()) + "]");
    GameWindowTagger tagger([&child] { return child.games(); });
    tagger.gamesChanged();
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.window.tag"), 1);
    hyprctl.set("stalled", {});
    tagger.scan();
    QVERIFY(QFile::remove(hyprctl.dir.filePath("stalled")));
    tagger.scan();
    QCOMPARE(hyprctl.count("eval|hl.dispatch(hl.dsp.window.tag"), 1);
  }
};

QTEST_GUILESS_MAIN(GameWindowTaggerTests)
#include "GameWindowTaggerTests.moc"
