#include "CoreTests.h"
#include "CoreTestSupport.h"

using namespace CoreTestSupport;

namespace {

class DelayedSteamModel final : public QAbstractListModel {
public:
  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override {
    return !parent.isValid() && m_available ? 1 : 0;
  }
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
    if (!m_available || !index.isValid() || index.row() != 0) {
      return {};
    }
    switch (role) {
    case GameRoles::Title:
      return QStringLiteral("Portal 2");
    case GameRoles::Source:
      return QStringLiteral("Steam");
    case GameRoles::Runner:
      return QString{};
    case GameRoles::AppId:
      return QStringLiteral("620");
    case GameRoles::Installed:
      return true;
    default:
      return {};
    }
  }
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override {
    return {{GameRoles::Title, "title"},
            {GameRoles::Source, "source"},
            {GameRoles::Runner, "runner"},
            {GameRoles::AppId, "appId"},
            {GameRoles::Installed, "installed"}};
  }
  void publish() {
    beginInsertRows({}, 0, 0);
    m_available = true;
    endInsertRows();
  }

private:
  bool m_available = false;
};

void createPcsx2Fixture(const QString& root, qint64 playedSeconds = 14) {
  const QString rom = root + QStringLiteral("/roms/Crash Twinsanity (USA).iso");
  writeFile(rom, "iso");
  writeFile(root + QStringLiteral("/inis/PCSX2.ini"), "[GameList]\n");
  const QByteArray pathBytes = rom.toUtf8();
  QByteArray cache;
  const auto appendU32 = [&cache](quint32 value) {
    for (int k = 0; k < 4; ++k) {
      cache.append(static_cast<char>((value >> (8 * k)) & 0xFF));
    }
  };
  const auto appendU64 = [&cache](quint64 value) {
    for (int k = 0; k < 8; ++k) {
      cache.append(static_cast<char>((value >> (8 * k)) & 0xFF));
    }
  };
  cache.append("GLCE");
  appendU32(34);  // current PCSX2 writes version 34
  appendU32(static_cast<quint32>(pathBytes.size()));
  cache.append(pathBytes);
  const QByteArray serialBytes = QByteArray("SLUS-20909");
  appendU32(static_cast<quint32>(serialBytes.size()));
  cache.append(serialBytes);
  const QByteArray titleBytes = QByteArray("Crash Twinsanity");
  appendU32(static_cast<quint32>(titleBytes.size()));
  cache.append(titleBytes);
  const QByteArray empty;
  appendU32(0);  // title_sort (empty)
  cache.append(empty);
  appendU32(0);  // title_en (empty)
  cache.append(empty);
  cache.append('\0');
  cache.append('\x06');
  appendU64(123456789ULL);
  appendU64(1700000000ULL);
  appendU32(0x1A2B3C4DU);
  cache.append('\0');
  writeFile(root + QStringLiteral("/cache/gamelist.cache"), cache);

  const QString playedLine = QStringLiteral("%1 %2 %3\n")
                                 .arg(QStringLiteral("SLUS-20909"), -32)
                                 .arg(playedSeconds, 20)
                                 .arg(1700000500, 20);
  writeFile(root + QStringLiteral("/inis/playtime.dat"), playedLine.toUtf8());
}

void createRyujinxFixture(const QString& root, const QString& romDirectory) {
  writeFile(root + QStringLiteral("/Config.json"),
            QStringLiteral("{\"version\":70,\"game_dirs\":[\"%1\"]}")
                .arg(romDirectory)
                .toUtf8());
  writeFile(romDirectory + QStringLiteral("/Zelda [0100abcd12345678][v0].nsp"), "rom");
  // Real layout: gui is a directory containing metadata.json.
  writeFile(root + QStringLiteral("/games/0100ABCD12345678/gui/metadata.json"),
            "{\"title\":\"Custom Title\",\"timespan_played\":\"01:00:00\","
            "\"last_played_utc\":\"2026-08-30T19:45:10Z\"}");
  writeFile(root + QStringLiteral("/games/0100ABCD12345678/covers/box.jpg"), "icon");
}

void createShadps4Fixture(const QString& root, const QString& gamesDirectory) {
  writeFile(root + QStringLiteral("/config.toml"),
            QStringLiteral("[GUI]\ninstallDirs = [\"%1\"]\n").arg(gamesDirectory).toUtf8());
  const QString game = gamesDirectory + QStringLiteral("/CUSA00001");
  writeFile(game + QStringLiteral("/eboot.bin"), "elf");
  writeFile(game + QStringLiteral("/sce_sys/param.sfo"),
            paramSfo(QStringLiteral("Bloodborne"), QStringLiteral("CUSA00001"),
                     QStringLiteral("gd")));
  writeFile(game + QStringLiteral("/sce_sys/icon0.png"), "icon");
  writeFile(game + QStringLiteral("/sce_sys/pic0.png"), "hero");
}

QByteArray pfs0WithTicket(const QByteArray& titleId) {
  const QByteArray name = titleId + QByteArrayLiteral("0000000000000012.tik");
  QByteArray strings = name;
  strings.append('\0');
  auto le32 = [](quint32 value) {
    QByteArray bytes(4, 0);
    for (int i = 0; i < 4; ++i) {
      bytes[i] = static_cast<char>((value >> (8 * i)) & 0xff);
    }
    return bytes;
  };
  auto le64 = [](quint64 value) {
    QByteArray bytes(8, 0);
    for (int i = 0; i < 8; ++i) {
      bytes[i] = static_cast<char>((value >> (8 * i)) & 0xff);
    }
    return bytes;
  };
  QByteArray out(QByteArrayLiteral("PFS0"));
  out += le32(1);
  out += le32(static_cast<quint32>(strings.size()));
  out += le32(0);
  out += le64(0);
  out += le64(1);
  out += le32(0);
  out += le32(0);
  out += strings;
  out += 'x';
  return out;
}

} // namespace

void CoreTests::launcherGamesPreserveCacheAndLaunchSafely() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString executable = directory.path() + QStringLiteral("/synthetic launcher");
  writeFile(executable, "#!/bin/sh\nprintf '%s\\n' \"$PWD\" \"$@\" > launch-result.txt\n" + QByteArray(kWaitForGameRelease));
  QVERIFY(
      QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  LauncherGameRecord game;
  game.gameId = QStringLiteral("fixture-port");
  game.title = QStringLiteral("Synthetic game");
  game.system = QStringLiteral("n64");
  game.path = executable;
  game.executable = executable;
  game.arguments = {QStringLiteral("two words"), QString{},
                    QStringLiteral("$(touch should-not-exist)")};
  game.directory = directory.path();
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  const LauncherGameModel::Definition definition{
      QStringLiteral("Ports"), QStringLiteral("ports"), QStringLiteral("Test"), {}};
  {
    LauncherGameModel model(definition, database);
    model.applyScan({{game}, {executable}, {}, false});
    QCOMPARE(model.rowCount(), 1);
    model.toggleFavorite(0);
    model.toggleHidden(0);
    const qint64 lastScan = model.lastScan();
    model.applyScan({{}, {executable}, {QStringLiteral("Drive unavailable")}, true});
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.lastScan(), lastScan);
    QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
    QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
    QVERIFY(model.errorText().contains(QStringLiteral("Drive unavailable")));
  }
  LauncherGameModel reloaded(definition, database);
  QCOMPARE(reloaded.gameIds(), QStringList{game.gameId});
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Hidden).toBool());
  GameLauncher launcher;
  launcher.m_trackTimer.setInterval(50);
  for (const QString& source : {QStringLiteral("Ports"), QStringLiteral("Kyty")}) {
    QVERIFY(launcher.launch(source, game.gameId, false, {}, game.path,
                            LauncherGameModel::launchTarget(game), game.system));
    QVERIFY(!launcher.trackedGames().isEmpty());
    QCOMPARE(launcher.trackedGames().first().toMap().value("path").toString(),
             source == QLatin1String("Ports") ? game.gameId : game.path);
    const auto output = [&directory] {
      QFile file(directory.path() + QStringLiteral("/launch-result.txt"));
      return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    QTRY_COMPARE_WITH_TIMEOUT(
        output(), directory.path().toUtf8() + "\ntwo words\n\n$(touch should-not-exist)\n", 3000);
    writeFile(directory.filePath("release-game"), {});
    QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
    QVERIFY(QFile::remove(directory.filePath("release-game")));
    QVERIFY(!QFileInfo::exists(directory.path() + QStringLiteral("/should-not-exist")));
    QVERIFY(QFile::remove(directory.path() + QStringLiteral("/launch-result.txt")));
  }
  QVERIFY(QFile::remove(executable));
  for (const QString& source : {QStringLiteral("Ports"), QStringLiteral("Kyty")}) {
    QVERIFY(!launcher.launch(source, game.gameId, false, {}, game.path,
                             LauncherGameModel::launchTarget(game), game.system));
    QVERIFY(!launcher.gameRunning());
    QVERIFY(launcher.lastError().contains(QStringLiteral("Rescan")));
    const QVariantMap inspection = launcher.inspect({{"source", source}, {"appId", game.gameId},
                                                      {"launchTarget", LauncherGameModel::launchTarget(game)}});
    QVERIFY(!inspection.value("available").toBool());
    QVERIFY(inspection.value("error").toString().contains(QStringLiteral("Rescan")));
    QVERIFY(!inspection.value("error").toString().contains(QStringLiteral("manual")));
  }
  const QVariantMap manualInspection = launcher.inspect({{"source", "Manual"}, {"appId", game.gameId},
                                                        {"launchTarget", LauncherGameModel::launchTarget(game)}});
  QVERIFY(manualInspection.value("error").toString().contains(QStringLiteral("manual game's path")));
  // Fresh discovery after an unmount can omit a standard root without a warning.
  // Its last observed games must remain cached rather than being treated as deletions.
  const QString drive = directory.path() + QStringLiteral("/portable-ps5");
  const QString dumpPath = drive + QStringLiteral("/game/eboot.bin");
  writeFile(dumpPath, "fixture");
  LauncherGameRecord dump = game;
  dump.path = dumpPath;
  reloaded.applyScan({{dump}, {drive}, {}, false});
  QVERIFY(QDir(drive).removeRecursively());
  reloaded.applyScan({{}, {}, {}, false});
  QCOMPARE(reloaded.rowCount(), 1);
  QVERIFY(reloaded.errorText().contains(QStringLiteral("Game folder is unavailable")));
  QVERIFY(QDir().mkpath(drive));
  reloaded.applyScan({{}, {directory.path()}, {}, false});
  QCOMPARE(reloaded.rowCount(), 0);
  reloaded.applyScan({{game}, {directory.path()}, {}, false});
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Hidden).toBool());
}

void CoreTests::nativePortAdvisorSuggestsAndLinksOnce() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QJsonArray entries;
  const QStringList systems{QStringLiteral("n64"), QStringLiteral("ps2"),
                            QStringLiteral("ps3"), QStringLiteral("ps4"),
                            QStringLiteral("ps5"), QStringLiteral("xbox360")};
  for (const QString& system : systems)
    entries.append(QJsonObject{{"id", system},
                               {"name", system + " port"},
                               {"game", "Fixture"},
                               {"system", system},
                               {"repo", "https://example.test/port"},
                               {"linux", true}});
  QString error;
  const PortCatalog catalog = PortCatalog::fromJson(
      QJsonDocument(QJsonObject{{"schema", 1}, {"ports", entries}}).toJson(), &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  LauncherGameModel ports({QStringLiteral("Ports"), QStringLiteral("ports"), {}, {}}, database);
  NativePortAdvisor advisor(catalog, &ports);
  QSignalSpy suggestionsChanged(&advisor, &NativePortAdvisor::installedPortsChanged);
  const QStringList sources{QStringLiteral("RetroArch"), QStringLiteral("PCSX2"),
                            QStringLiteral("RPCS3"),     QStringLiteral("shadPS4"),
                            QStringLiteral("Kyty"),      QStringLiteral("Xenia")};
  for (int i = 0; i < systems.size(); ++i) {
    const auto suggestions =
        advisor.portsFor({{"source", sources[i]}, {"system", systems[i]}, {"title", "Fixture"}});
    QCOMPARE(suggestions.size(), 1);
    QCOMPARE(suggestions.first().toMap().value("id").toString(), systems[i]);
  }
  QVERIFY(
      advisor.portsFor({{"source", "Steam"}, {"system", "ps4"}, {"title", "Fixture"}}).isEmpty());
  LauncherGameRecord installed;
  installed.gameId = QStringLiteral("ps4");
  installed.executable = QStandardPaths::findExecutable(QStringLiteral("true"));
  installed.path = installed.executable;
  installed.directory = directory.path();
  installed.title = QStringLiteral("Fixture");
  installed.system = QStringLiteral("ps4");
  ports.applyScan({{installed}, {directory.path()}, {}, false});
  QCOMPARE(suggestionsChanged.count(), 1);
  QCOMPARE(advisor.revision(), 1);
  QVERIFY(
      advisor.portsFor({{"source", "shadPS4"}, {"system", "ps4"}, {"title", "Fixture"}}).isEmpty());
  LauncherGameModel dumps({QStringLiteral("shadPS4"), QStringLiteral("fixture_dumps"), {}, {}},
                          database);
  installed.gameId = QStringLiteral("CUSA12345");
  dumps.applyScan({{installed}, {directory.path()}, {}, false});
  {
    UnifiedGameModel unified(database);
    unified.addSourceModel(&ports);
    unified.addSourceModel(&dumps);
    int inspections = 0;
    unified.setLaunchInspector([&inspections](const QVariantMap&) {
      ++inspections;
      return QVariantMap{};
    });
    advisor.linkInstalledPorts(&unified);
    QCOMPARE(inspections, 0);
    QCOMPARE(unified.rowCount(), 1);
    QCOMPARE(unified.installations(0).size(), 2);
    QCOMPARE(unified.preferredInstallation(0).value("source").toString(), QStringLiteral("Ports"));
    QVERIFY(unified.unlinkGames(0));
    QCOMPARE(unified.rowCount(), 2);
    advisor.linkInstalledPorts(&unified);
    QCOMPARE(unified.rowCount(), 2);
  }
  UnifiedGameModel restarted(database);
  restarted.addSourceModel(&ports);
  restarted.addSourceModel(&dumps);
  advisor.linkInstalledPorts(&restarted);
  QCOMPARE(restarted.rowCount(), 2);

  // An existing manual group also counts as an observed pair. Preserve its chosen launch
  // installation, and do not put it back together after the player separates it.
  const QString manualDatabase = directory.path() + QStringLiteral("/manual-links.sqlite3");
  {
    UnifiedGameModel manual(manualDatabase);
    manual.addSourceModel(&dumps);
    manual.addSourceModel(&ports);
    QVERIFY(manual.linkGames(0, QStringLiteral("Ports"), {}, QStringLiteral("ps4")));
    QVERIFY(manual.setPreferredInstallation(0, QStringLiteral("shadPS4"), {},
                                            QStringLiteral("CUSA12345")));
    advisor.linkInstalledPorts(&manual);
    QCOMPARE(manual.rowCount(), 1);
    QCOMPARE(manual.preferredInstallation(0).value("source").toString(), QStringLiteral("shadPS4"));
    QVERIFY(manual.unlinkGames(0));
    advisor.linkInstalledPorts(&manual);
    QCOMPARE(manual.rowCount(), 2);
  }
  UnifiedGameModel manualRestarted(manualDatabase);
  manualRestarted.addSourceModel(&dumps);
  manualRestarted.addSourceModel(&ports);
  advisor.linkInstalledPorts(&manualRestarted);
  QCOMPARE(manualRestarted.rowCount(), 2);
}

void CoreTests::nativePortsKeepSeparateHistoryForSharedExecutables() {
  QTemporaryDir directory;
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-native-port-history");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QVERIFY(SessionDatabase::insertClosedSession(database, "port-a", "Ports", 1000, 4600,
                                                 3600, 1, 1));
    QVERIFY(SessionDatabase::insertClosedSession(database, "port-b", "Ports", 5000, 5120,
                                                 120, 2, 2));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
  PlaySessionStore store(path);
  LauncherGameModel ports({QStringLiteral("Ports"), QStringLiteral("ports"), {}, {}}, path, &store);
  LauncherGameRecord first;
  first.gameId = QStringLiteral("port-a");
  first.title = QStringLiteral("First port");
  first.path = QStandardPaths::findExecutable(QStringLiteral("sh"));
  first.executable = first.path;
  first.directory = directory.path();
  LauncherGameRecord second = first;
  second.gameId = QStringLiteral("port-b");
  second.title = QStringLiteral("Second port");
  ports.applyScan({{first, second}, {directory.path()}, {}, false});
  QCOMPARE(ports.rowCount(), 2);
  const QModelIndex a = ports.index(0);
  const QModelIndex b = ports.index(1);
  QCOMPARE(a.data(GameRoles::InstallPath), b.data(GameRoles::InstallPath));
  QCOMPARE(a.data(GameRoles::PlaytimeSeconds).toLongLong(), qint64(3600));
  QCOMPARE(b.data(GameRoles::PlaytimeSeconds).toLongLong(), qint64(120));
  QCOMPARE(a.data(GameRoles::Hours).toInt(), 1);
  QCOMPARE(b.data(GameRoles::Hours).toInt(), 0);
  QCOMPARE(a.data(GameRoles::LastPlayed).toLongLong(), qint64(4600));
  QCOMPARE(b.data(GameRoles::LastPlayed).toLongLong(), qint64(5120));
  QVERIFY(a.data(GameRoles::Recent).toBool());
  QVERIFY(b.data(GameRoles::Recent).toBool());
  QVERIFY(!a.data(GameRoles::PlaytimeProvenance).toString().isEmpty());
}

void CoreTests::nativePortAdvisorAvoidsLaunchInspection() {
  class CountingSource : public QIdentityProxyModel {
  public:
    mutable QSet<int> reads;
    QVariant data(const QModelIndex& index, int role) const override {
      reads.insert(role);
      return QIdentityProxyModel::data(index, role);
    }
  } source;
  QTemporaryDir directory;
  const QString database = directory.filePath(QStringLiteral("library.sqlite3"));
  StatsSourceModel dumps({{QStringLiteral("Fixture"), QStringLiteral("RetroArch"),
                           QStringLiteral("snes"), QStringLiteral("irrelevant"), {}},
                          {QStringLiteral("Fixture"), QStringLiteral("shadPS4"),
                           QStringLiteral("ps4"), QStringLiteral("dump"), {}}});
  source.setSourceModel(&dumps);
  UnifiedGameModel unified(database);
  unified.addSourceModel(&source);
  LauncherGameModel installed({QStringLiteral("Ports"), QStringLiteral("ports"), {}, {}}, database);
  NativePortAdvisor advisor(PortCatalog::bundled(), &installed);
  source.reads.clear();
  advisor.linkInstalledPorts(&unified);
  QVERIFY(source.reads.isEmpty()); // No installed ports means no library walk at all.

  LauncherGameRecord port;
  port.gameId = QStringLiteral("bbport");
  port.title = QStringLiteral("Bloodborne");
  port.system = QStringLiteral("ps4");
  installed.applyScan({{port}, {directory.path()}, {}, false});
  int inspections = 0;
  unified.setLaunchInspector([&inspections](const QVariantMap&) {
    ++inspections;
    return QVariantMap{};
  });
  source.reads.clear();
  advisor.linkInstalledPorts(&unified);
  QCOMPARE(inspections, 0);
  QCOMPARE(unified.rowCount(), 2); // An unrelated console or title cannot match.
  QVERIFY(!source.reads.contains(GameRoles::InstallPath));
  QVERIFY(!source.reads.contains(GameRoles::LaunchTarget));
  const auto members = unified.installationIdentities(0);
  QCOMPARE(members.size(), 1);
  QVERIFY(!members.first().toMap().contains(QStringLiteral("launchAvailable")));
}

void CoreTests::manualGamesImportEditLaunchAndRemove() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString executable = directory.path() + QStringLiteral("/native game");
  writeFile(executable, "#!/bin/sh\nprintf '%s\\n' \"$PWD\" \"$@\" > launch-result.txt\n" + QByteArray(kWaitForGameRelease));
  QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  QString id;
  {
    ManualGameModel manual(database);
    QVariantMap draft = manual.draftFromFile(QUrl::fromLocalFile(executable));
    QCOMPARE(draft.value(QStringLiteral("executable")).toString(), executable);
    draft.insert(QStringLiteral("title"), QStringLiteral("Native Test"));
    draft.insert(QStringLiteral("arguments"), QStringList{QStringLiteral("two words"), QString{}, QStringLiteral("$literal")});
    id = manual.saveEntry(draft);
    QVERIFY2(!id.isEmpty(), qPrintable(manual.lastError()));
    QCOMPARE(manual.rowCount(), 1);
    UnifiedGameModel unified(database);
    unified.addSourceModel(&manual);
    LibraryFilterModel library;
    library.setSourceModel(&unified);
    library.setSourceFilter(QStringLiteral("Manual"));
    QCOMPARE(library.rowCount(), 1);
    library.toggleFavorite(0);
    QVERIFY(library.setTags(0, QStringLiteral("native, indie")));
    QVERIFY(library.createCollection(QStringLiteral("Local")));
    QVERIFY(library.setCollectionMembership(0, QStringLiteral("Local"), true));
    GameLauncher launcher;
    launcher.m_trackTimer.setInterval(50);
    QString error;
    QVERIFY2(PlayRequest::perform(unified, launcher, LaunchKey::parse(QStringLiteral("Manual::") + id), &error),
             qPrintable(error));
    QVERIFY(launcher.gameRunning());
    const QString output = directory.path() + QStringLiteral("/launch-result.txt");
    // The script creates the file before it has written to it: wait for the whole output.
    const auto launched = [&output] {
      QFile result(output);
      return result.open(QIODevice::ReadOnly) ? result.readAll() : QByteArray{};
    };
    QTRY_COMPARE_WITH_TIMEOUT(launched(), directory.path().toUtf8() + "\ntwo words\n\n$literal\n", 3000);
    writeFile(directory.filePath("release-game"), {});
    QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
    QVERIFY(library.get(0).value(QStringLiteral("lastPlayed")).toLongLong() > 0);
    draft = manual.get(id);
    draft.insert(QStringLiteral("title"), QStringLiteral("Renamed Test"));
    QCOMPARE(manual.saveEntry(draft), id);
    QCOMPARE(manual.rowCount(), 1);
    QVERIFY(library.get(0).value(QStringLiteral("favorite")).toBool());
    QCOMPARE(library.get(0).value(QStringLiteral("title")).toString(), QStringLiteral("Renamed Test"));
  }
  ManualGameModel reloaded(database);
  QCOMPARE(reloaded.get(id).value(QStringLiteral("title")).toString(), QStringLiteral("Renamed Test"));
  QVERIFY(reloaded.get(id).value(QStringLiteral("favorite")).toBool());
  const QString desktop = directory.path() + QStringLiteral("/native.desktop");
  writeFile(desktop, QStringLiteral("[Desktop Entry]\nType=Application\nName=Desktop Game\nIcon=game-icon\n"
                                   "Exec=\"%1\" \"two words\" %% %c %k %i %U\nPath=%2\n")
                        .arg(executable, directory.path()).toUtf8());
  const QVariantMap imported = reloaded.draftFromFile(QUrl::fromLocalFile(desktop));
  QCOMPARE(imported.value(QStringLiteral("arguments")).toStringList(),
           QStringList({QStringLiteral("two words"), QStringLiteral("%"), QStringLiteral("Desktop Game"),
                        desktop, QStringLiteral("--icon"), QStringLiteral("game-icon")}));
  QCOMPARE(imported.value(QStringLiteral("directory")).toString(), directory.path());
  QVERIFY(!reloaded.saveEntry(imported).isEmpty());
  QCOMPARE(reloaded.rowCount(), 2);
  writeFile(desktop, "[Desktop Entry]\nType=Application\nName=Bad\nExec=true %Z\n");
  QVERIFY(reloaded.draftFromFile(QUrl::fromLocalFile(desktop)).isEmpty());
  QVERIFY(QFile::rename(executable, executable + QStringLiteral(" moved")));
  QString error;
  const QString target = reloaded.data(reloaded.index(0), GameRoles::LaunchTarget).toString();
  const QString targetId = reloaded.data(reloaded.index(0), GameRoles::AppId).toString();
  QVERIFY(!ManualGameModel::validateLaunch(target, targetId, nullptr, nullptr, nullptr, &error));
  QVERIFY(error.contains(QStringLiteral("missing")));
  QCOMPARE(reloaded.rowCount(), 2);
  MockGameModel demo(nullptr, 1);
  UnifiedGameModel linked(database);
  linked.addSourceModel(&demo);
  linked.addSourceModel(&reloaded);
  QVERIFY(linked.linkGames(0, QStringLiteral("Manual"), QString{}, id));
  LibraryFilterModel filtered;
  filtered.setSourceModel(&linked);
  filtered.setSourceFilter(QStringLiteral("Manual"));
  QVERIFY(filtered.indexOf(QStringLiteral("Manual"), QString{}, id) >= 0);
  QVERIFY(reloaded.removeEntry(id));
  QCOMPARE(filtered.indexOf(QStringLiteral("Manual"), QString{}, id), -1);
  QVERIFY(reloaded.get(id).isEmpty());
  QVERIFY(QFileInfo::exists(executable + QStringLiteral(" moved")));
  ManualGameModel afterRemoval(database);
  QCOMPARE(afterRemoval.rowCount(), 1);
  // Removed entries are inactive rows; backups carry only what the library shows.
  BackupPayload snapshot;
  QString snapshotError;
  QVERIFY2(BackupSnapshot::capture(database, {}, &snapshot, &snapshotError), qPrintable(snapshotError));
  QCOMPARE(snapshot.library.value("manual_games").toArray().size(), 1);
  for (const auto& flag : snapshot.library.value("user_game_flags").toArray())
    QVERIFY(flag.toObject().value("app_id").toString() != id);
  // The editor and the backup validator share one title limit.
  QVariantMap longTitle = afterRemoval.get(afterRemoval.data(afterRemoval.index(0), GameRoles::AppId).toString());
  longTitle.insert(QStringLiteral("title"), QString(PersonalDataRules::kMaxManualTitleLength + 1, QLatin1Char('x')));
  QVERIFY(afterRemoval.saveEntry(longTitle).isEmpty());
  longTitle.insert(QStringLiteral("title"), QStringLiteral("bad\u0085title"));
  QVERIFY(afterRemoval.saveEntry(longTitle).isEmpty());
}

void CoreTests::gogFoldersPersistAndHandleDisconnectedRoots() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString config = directory.path() + QStringLiteral("/settings.toml");
  const QString first = directory.path() + QStringLiteral("/GOG \"one\" é");
  const QString second = directory.path() + QStringLiteral("/GOG two");
  const auto addGame = [](const QString& root, const QString& id, const QString& title) {
    const QJsonObject task{{QStringLiteral("type"), QStringLiteral("FileTask")},
                           {QStringLiteral("isPrimary"), true},
                           {QStringLiteral("path"), QStringLiteral("start.sh")}};
    const QJsonObject manifest{{QStringLiteral("name"), title},
                               {QStringLiteral("playTasks"), QJsonArray{task}}};
    writeFile(root + QStringLiteral("/game/goggame-%1.info").arg(id),
              QJsonDocument(manifest).toJson());
    writeFile(root + QStringLiteral("/game/start.sh"), "#!/bin/sh\n");
  };
  addGame(first, QStringLiteral("101"), QStringLiteral("First"));
  addGame(second, QStringLiteral("202"), QStringLiteral("Second"));
  {
    AppSettings settings(config);
    QVERIFY(settings.addGogLibraryPath(QUrl::fromLocalFile(first).toString()));
    QVERIFY(settings.addGogLibraryPath(first + QStringLiteral("/../") + QFileInfo(first).fileName()));
    QCOMPARE(settings.gogLibraryPaths().size(), 1);
    QVERIFY(settings.addGogLibraryPath(second));
    QVERIFY(!settings.addGogLibraryPath(QStringLiteral("relative/path")));
    QVERIFY(!settings.addGogLibraryPath(QStringLiteral("https://example.test/games")));
    QVERIFY(!settings.addGogLibraryPath(first + QLatin1Char('\n')));
    QCOMPARE(settings.gogLibraryPathStatus(first), QStringLiteral("Available"));
  }
  AppSettings reloaded(config);
  QCOMPARE(reloaded.gogLibraryPaths(), QStringList({first, second}));
  const auto discovered = HeroicScanner::discoverRoots(reloaded.gogLibraryPaths());
  QVERIFY(discovered.contains(first));
  QVERIFY(discovered.contains(second));
  const auto scan = HeroicScanner::scan({first, second, first});
  QCOMPARE(scan.games.size(), 2);
  HeroicGameModel model(directory.path() + QStringLiteral("/library.sqlite3"));
  model.setGogLibraryPaths({first, second});
  model.refreshFromRoots({first, second});
  QCOMPARE(model.rowCount(), 2);
  const auto rowFor = [&model](const QString& id) {
    for (int row = 0; row < model.rowCount(); ++row)
      if (model.data(model.index(row), GameRoles::AppId).toString() == id) return row;
    return -1;
  };
  model.toggleFavorite(rowFor(QStringLiteral("101")));
  QVERIFY(QDir().rename(first, first + QStringLiteral(" offline")));
  QVERIFY(HeroicScanner::discoverRoots(reloaded.gogLibraryPaths()).contains(first));
  QVERIFY(reloaded.gogLibraryPathStatus(first).startsWith(QStringLiteral("Unavailable")));
  addGame(second, QStringLiteral("202"), QStringLiteral("Updated"));
  model.refreshFromRoots({first, second});
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(model.errorText().contains(first));
  QCOMPARE(model.data(model.index(rowFor(QStringLiteral("202"))), GameRoles::Title).toString(),
           QStringLiteral("Updated"));
  QVERIFY(model.data(model.index(rowFor(QStringLiteral("101"))), GameRoles::Favorite).toBool());
  QVERIFY(QDir().rename(first + QStringLiteral(" offline"), first));
  model.refreshFromRoots({first, second});
  QVERIFY(!model.errorText().contains(QStringLiteral("GOG folder unavailable")));
  QVERIFY(reloaded.removeGogLibraryPath(first));
  QVERIFY(reloaded.removeGogLibraryPath(second));
  model.setGogLibraryPaths(reloaded.gogLibraryPaths());
  model.refreshFromRoots({});
  QCOMPARE(model.rowCount(), 0);
  QVERIFY(QFileInfo::exists(first + QStringLiteral("/game/goggame-101.info")));
  model.setGogLibraryPaths({first});
  model.refreshFromRoots({first});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  // Closing before the rescan finishes cannot resurrect an explicitly removed folder.
  model.setGogLibraryPaths({});
  HeroicGameModel restarted(directory.path() + QStringLiteral("/library.sqlite3"));
  restarted.setGogLibraryPaths({});
  restarted.refreshFromRoots({});
  QCOMPARE(restarted.rowCount(), 0);
  AppSettings empty(config);
  QVERIFY(empty.gogLibraryPaths().isEmpty());
  // A failed settings write must not report a folder as saved in memory.
  AppSettings unwritable(directory.path());
  QVERIFY(!unwritable.addGogLibraryPath(first));
  QVERIFY(unwritable.gogLibraryPaths().isEmpty());
}

void CoreTests::motionFollowsSystemUnlessChosen() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/config.toml");
  const auto readConfig = [&path] {
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                            : QString();
  };
  {
    AppSettings settings(path);
    QCOMPARE(settings.motionPreference(), QStringLiteral("system"));
    QVERIFY(!settings.reducedMotion());
    QSignalSpy changed(&settings, &AppSettings::reducedMotionChanged);
    settings.setSystemReducedMotion(true);
    QCOMPARE(changed.count(), 1);
    QVERIFY(settings.reducedMotion());
    // An explicit choice wins over the desktop, and an unknown one is ignored.
    settings.setMotionPreference(QStringLiteral("full"));
    QVERIFY(!settings.reducedMotion());
    settings.setMotionPreference(QStringLiteral("fast"));
    QCOMPARE(settings.motionPreference(), QStringLiteral("full"));
  }
  QVERIFY(readConfig().contains(QStringLiteral("motion = \"full\"")));
  QCOMPARE(AppSettings(path).motionPreference(), QStringLiteral("full"));

  // Older versions wrote reduced_motion = false on every save, so it means the default.
  writeFile(path, "reduced_motion = false\n");
  QCOMPARE(AppSettings(path).motionPreference(), QStringLiteral("system"));
  writeFile(path, "reduced_motion = true\n");
  QCOMPARE(AppSettings(path).motionPreference(), QStringLiteral("reduced"));
  {
    AppSettings settings(path);
    settings.setReducedMotion(false);
    QCOMPARE(settings.motionPreference(), QStringLiteral("full"));
  }
  // An older version reading the file still sees the explicit choice.
  QVERIFY(readConfig().contains(QStringLiteral("reduced_motion = false")));

  // Backups carry the choice, and old backups migrate the same way as old config files.
  AppSettings settings(path);
  QVERIFY(settings.applyBackupSettings({{"reduced_motion", false}}, true));
  QCOMPARE(settings.motionPreference(), QStringLiteral("system"));
  QVERIFY(settings.applyBackupSettings({{"reduced_motion", true}}, false));
  QCOMPARE(settings.motionPreference(), QStringLiteral("reduced"));
  QVERIFY(settings.applyBackupSettings({{"motion", "full"}}, false));
  QCOMPARE(settings.motionPreference(), QStringLiteral("full"));
  QVERIFY(!settings.applyBackupSettings({{"motion", "fast"}}, false));
  QCOMPARE(settings.backupSettings().value("motion").toString(), QStringLiteral("full"));
  // A partial merge without either motion key keeps the current choice.
  QVERIFY(settings.applyBackupSettings({{"library_sort_mode", "installed"}}, false));
  QCOMPARE(settings.motionPreference(), QStringLiteral("full"));

  // Detection asks the desktop tools on PATH, and only asks hyprctl inside Hyprland.
  {
    const QString bin = directory.path() + QStringLiteral("/bin");
    QVERIFY(QDir().mkpath(bin));
    const QString hyprctlRan = directory.path() + QStringLiteral("/hyprctl-ran");
    const auto writeTool = [&bin](const QString& name, const QByteArray& script) {
      writeFile(bin + QLatin1Char('/') + name, script);
      return QFile::setPermissions(bin + QLatin1Char('/') + name,
                                   QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    };
    QVERIFY(writeTool(QStringLiteral("hyprctl"),
                      "#!/bin/sh\n: > '" + hyprctlRan.toUtf8() + "'\necho '{\"int\":0}'\n"));
    // gsettings says animations are off but fails, so its answer does not count.
    QVERIFY(writeTool(QStringLiteral("gsettings"), "#!/bin/sh\necho false\nexit 1\n"));
    const auto restorePath = redirectPath(bin);
    const bool signatureWasSet = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    const QByteArray previousSignature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
    const auto restoreSignature = qScopeGuard([signatureWasSet, previousSignature] {
      if (signatureWasSet) {
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", previousSignature);
      } else {
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
      }
    });
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
    AppSettings detecting(directory.path() + QStringLiteral("/detect.toml"));
    detecting.detectSystemReducedMotion();
    QVERIFY(!detecting.findChildren<QProcess*>().isEmpty());
    QTRY_VERIFY(detecting.findChildren<QProcess*>().isEmpty());
    QVERIFY(!detecting.reducedMotion());
    QVERIFY(!QFile::exists(hyprctlRan));

    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "motion-test");
    QSignalSpy changed(&detecting, &AppSettings::reducedMotionChanged);
    detecting.detectSystemReducedMotion();
    QVERIFY(changed.wait());
    QVERIFY(QFile::exists(hyprctlRan));
    QVERIFY(detecting.reducedMotion());
  }

  QVERIFY(AppSettings::hyprlandAnimationsDisabled(
      R"({"option":"animations:enabled","int":0,"set":true})"));
  QVERIFY(!AppSettings::hyprlandAnimationsDisabled(
      R"({"option":"animations:enabled","int":1,"set":false})"));
  QVERIFY(AppSettings::hyprlandAnimationsDisabled(R"({"option":"animations:enabled","bool":false})"));
  QVERIFY(!AppSettings::hyprlandAnimationsDisabled("no such option"));
  QVERIFY(AppSettings::gtkAnimationsDisabled("false\n"));
  QVERIFY(!AppSettings::gtkAnimationsDisabled("true\n"));
  QVERIFY(!AppSettings::gtkAnimationsDisabled(""));
}

void CoreTests::textSizeFollowsSystemUnlessChosen() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/config.toml");
  {
    AppSettings settings(path);
    QCOMPARE(settings.textSizePreference(), 0);
    QCOMPARE(settings.textSize(), 100);
    QSignalSpy changed(&settings, &AppSettings::textSizeChanged);
    settings.setSystemTextSize(130);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(settings.textSize(), 130);
    // An explicit choice wins over the desktop, and a size Settings does not offer is ignored.
    settings.setTextSizePreference(150);
    QCOMPARE(settings.textSize(), 150);
    settings.setTextSizePreference(120);
    settings.setSystemTextSize(120);
    QCOMPARE(settings.textSizePreference(), 150);
    QCOMPARE(settings.systemTextSize(), 130);
  }
  QCOMPARE(AppSettings(path).textSizePreference(), 150);
  {
    AppSettings settings(path);
    settings.setTextSizePreference(0);
  }
  QCOMPARE(AppSettings(path).textSizePreference(), 0);
  writeFile(path, "text_size = 115\n");
  QCOMPARE(AppSettings(path).textSize(), 115);
  writeFile(path, "text_size = 400\n");
  QCOMPARE(AppSettings(path).textSizePreference(), 0);

  // Backups carry the choice; archives from before it existed keep the current one.
  AppSettings settings(path);
  QVERIFY(settings.applyBackupSettings({{"text_size", 90}}, false));
  QCOMPARE(settings.textSizePreference(), 90);
  QCOMPARE(settings.backupSettings().value("text_size").toInt(), 90);
  QVERIFY(!settings.applyBackupSettings({{"text_size", 120}}, false));
  QVERIFY(!settings.applyBackupSettings({{"text_size", "130"}}, false));
  QVERIFY(!settings.applyBackupSettings({{"text_size", 130.5}}, false));
  QCOMPARE(settings.textSizePreference(), 90);
  QVERIFY(settings.applyBackupSettings({{"library_sort_mode", "installed"}}, true));
  QCOMPARE(settings.textSizePreference(), 90);
  QVERIFY(settings.applyBackupSettings({{"text_size", 0}}, false));
  QCOMPARE(settings.textSizePreference(), 0);

  // The desktop's text scaling factor snaps to the nearest size Settings offers.
  QCOMPARE(AppSettings::gtkTextSize("1.0\n"), 100);
  QCOMPARE(AppSettings::gtkTextSize("1.25\n"), 130);
  QCOMPARE(AppSettings::gtkTextSize("1.1\n"), 115);
  QCOMPARE(AppSettings::gtkTextSize("0.8\n"), 90);
  QCOMPARE(AppSettings::gtkTextSize("2.0\n"), 150);
  QCOMPARE(AppSettings::gtkTextSize(""), 0);
  QCOMPARE(AppSettings::gtkTextSize("No such schema"), 0);
  QCOMPARE(AppSettings::gtkTextSize("0\n"), 0);

  // Detection asks gsettings on PATH and keeps 100% when it fails.
  const QString bin = directory.path() + QStringLiteral("/bin");
  QVERIFY(QDir().mkpath(bin));
  const QString tool = bin + QStringLiteral("/gsettings");
  const auto restorePath = redirectPath(bin);
  writeFile(tool, "#!/bin/sh\necho 1.5\nexit 1\n");
  QVERIFY(QFile::setPermissions(tool, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  AppSettings detecting(directory.path() + QStringLiteral("/detect.toml"));
  detecting.detectSystemTextSize();
  QVERIFY(!detecting.findChildren<QProcess*>().isEmpty());
  QTRY_VERIFY(detecting.findChildren<QProcess*>().isEmpty());
  QCOMPARE(detecting.textSize(), 100);
  writeFile(tool, "#!/bin/sh\n[ \"$3\" = text-scaling-factor ] && echo 1.5\n");
  QSignalSpy changed(&detecting, &AppSettings::textSizeChanged);
  detecting.detectSystemTextSize();
  QVERIFY(changed.wait());
  QCOMPARE(detecting.systemTextSize(), 150);
  QCOMPARE(detecting.textSize(), 150);
  QCOMPARE(detecting.textSizePreference(), 0);
}

void CoreTests::settingsPersistReducedMotionAndCacheLimit() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/config.toml");
  {
    AppSettings settings(path);
    QVERIFY(!settings.closeAfterLaunch());
    QVERIFY(!settings.couchModeEnabled());
    QCOMPARE(settings.couchLibraryView(), QStringLiteral("detail"));
    QCOMPARE(settings.librarySortMode(), 0);
    settings.setReducedMotion(true);
    settings.setArtworkCacheLimitMb(512);
    settings.setSteamId(QStringLiteral("76561198000000000"));
    settings.setIgdbClientId(QStringLiteral("publicclient123"));
    settings.setSteamEnabled(false);
    settings.setLutrisEnabled(false);
    settings.setGogEnabled(false);
    settings.setFaugusEnabled(false);
    settings.setRetroArchEnabled(false);
    QVERIFY(settings.pcsx2AutoEnabled());
    QVERIFY(settings.rpcs3AutoEnabled());
    QVERIFY(settings.ppssppAutoEnabled());
    QVERIFY(settings.ryujinxAutoEnabled());
    QVERIFY(settings.shadps4AutoEnabled());
    QVERIFY(settings.cemuAutoEnabled());
    QVERIFY(settings.melondsAutoEnabled());
    QVERIFY(settings.consolePortalsEnabled());
    settings.setPcsx2Enabled(false);  // explicit: clears the auto flag
    settings.setRpcs3Enabled(true);
    settings.setPpssppEnabled(true);
    settings.setRyujinxEnabled(false);
    settings.setShadps4Enabled(false);
    settings.setCemuEnabled(false);
    settings.setMelondsEnabled(true);
    settings.setConsolePortalsEnabled(false);
    settings.setPreferStandaloneEmulators(true);
    settings.setRomFolders({QStringLiteral("/roms/snes|snes")});
    settings.setBattleNetEnabled(false);
    settings.setRommUrl(QStringLiteral("https://romm.example.test/library/"));
    settings.setRommLibraryRoot(QStringLiteral("/mnt/romm library"));
    settings.setRommEnabled(true);
    settings.setRommUrl(QStringLiteral("https://user:secret@invalid.example.test"));
    QCOMPARE(settings.rommUrl(), QStringLiteral("https://romm.example.test/library"));
    settings.setRommLibraryRoot(QStringLiteral("relative/path"));
    QCOMPARE(settings.rommLibraryRoot(), QStringLiteral("/mnt/romm library"));
    QVERIFY(!settings.backupSettings().contains(QStringLiteral("romm_url")));
    QVERIFY(!settings.backupSettings().contains(QStringLiteral("romm_library_root")));
    QVERIFY(!settings.backupSettings().contains(QStringLiteral("romm_enabled")));
    settings.setCloseAfterLaunch(true);
    settings.setCouchModeEnabled(true);
    settings.setCouchLibraryView(QStringLiteral("grid"));
    settings.setLibrarySortMode(5);
  }
  AppSettings reloaded(path);
  QVERIFY(reloaded.reducedMotion());
  QCOMPARE(reloaded.artworkCacheLimitMb(), 512);
  QCOMPARE(reloaded.steamId(), QStringLiteral("76561198000000000"));
  QCOMPARE(reloaded.igdbClientId(), QStringLiteral("publicclient123"));
  QVERIFY(!reloaded.steamEnabled());
  QVERIFY(!reloaded.lutrisEnabled());
  QVERIFY(reloaded.heroicEnabled());
  QVERIFY(!reloaded.gogEnabled());
  QVERIFY(!reloaded.faugusEnabled());
  QVERIFY(!reloaded.retroArchEnabled());
  QVERIFY(!reloaded.pcsx2Enabled());
  QVERIFY(reloaded.rpcs3Enabled());
  QVERIFY(reloaded.ppssppEnabled());
  QVERIFY(!reloaded.ryujinxEnabled());
  QVERIFY(!reloaded.shadps4Enabled());
  QVERIFY(!reloaded.cemuEnabled());
  QVERIFY(reloaded.melondsEnabled());
  QVERIFY(!reloaded.pcsx2AutoEnabled());  // explicit write cleared auto-detection
  QVERIFY(!reloaded.rpcs3AutoEnabled());
  QVERIFY(!reloaded.ppssppAutoEnabled());
  QVERIFY(!reloaded.ryujinxAutoEnabled());
  QVERIFY(!reloaded.shadps4AutoEnabled());
  QVERIFY(!reloaded.cemuAutoEnabled());
  QVERIFY(!reloaded.melondsAutoEnabled());
  QVERIFY(!reloaded.consolePortalsEnabled());
  QVERIFY(reloaded.preferStandaloneEmulators());
  QCOMPARE(reloaded.romFolders(), QStringList({QStringLiteral("/roms/snes|snes")}));
  QVERIFY(!reloaded.battleNetEnabled());
  QVERIFY(reloaded.rommEnabled());
  QCOMPARE(reloaded.rommUrl(), QStringLiteral("https://romm.example.test/library"));
  QCOMPARE(reloaded.rommLibraryRoot(), QStringLiteral("/mnt/romm library"));
  QVERIFY(reloaded.closeAfterLaunch());
  QVERIFY(reloaded.couchModeEnabled());
  QCOMPARE(reloaded.couchLibraryView(), QStringLiteral("grid"));
  QCOMPARE(reloaded.librarySortMode(), 5);
  reloaded.setLibrarySortMode(7);  // out of range falls back to title
  QCOMPARE(reloaded.librarySortMode(), 0);

  // A config without emulator keys keeps auto-detection pending and the keys absent
  // even after unrelated settings change.
  const QString autoPath = directory.path() + QStringLiteral("/auto.toml");
  {
    AppSettings settings(autoPath);
    settings.setReducedMotion(true);
  }
  QFile autoConfig(autoPath);
  QVERIFY(autoConfig.open(QIODevice::ReadOnly));
  const QString autoContents = QString::fromUtf8(autoConfig.readAll());
  autoConfig.close();
  QVERIFY(!autoContents.contains(QStringLiteral("pcsx2_enabled")));
  QVERIFY(!autoContents.contains(QStringLiteral("rpcs3_enabled")));
  QVERIFY(!autoContents.contains(QStringLiteral("ppsspp_enabled")));
  QVERIFY(!autoContents.contains(QStringLiteral("ryujinx_enabled")));
  QVERIFY(!autoContents.contains(QStringLiteral("shadps4_enabled")));
  QVERIFY(!autoContents.contains(QStringLiteral("cemu_enabled")));
  QVERIFY(!autoContents.contains(QStringLiteral("melonds_enabled")));
  AppSettings autoReloaded(autoPath);
  QVERIFY(autoReloaded.pcsx2AutoEnabled());
  QVERIFY(autoReloaded.rpcs3AutoEnabled());
  QVERIFY(autoReloaded.ppssppAutoEnabled());
  QVERIFY(autoReloaded.ryujinxAutoEnabled());
  QVERIFY(autoReloaded.shadps4AutoEnabled());
  QVERIFY(autoReloaded.cemuAutoEnabled());
  QVERIFY(autoReloaded.melondsAutoEnabled());
  QVERIFY(autoReloaded.consolePortalsEnabled());
  QVERIFY(!autoReloaded.pcsx2Enabled());
}

void CoreTests::launchKeysRoundTripAndResolveInstallations() {
  const LaunchKey heroic = LaunchKey::parse(QStringLiteral("Heroic:legendary:Sugar"));
  QVERIFY(heroic.isValid());
  QCOMPARE(heroic.source, QStringLiteral("Heroic"));
  QCOMPARE(heroic.runner, QStringLiteral("legendary"));
  QCOMPARE(heroic.appId, QStringLiteral("Sugar"));
  QCOMPARE(heroic.toString(), QStringLiteral("Heroic:legendary:Sugar"));
  // RetroArch ids are content paths, so everything after the second colon belongs to the id.
  const LaunchKey retro = LaunchKey::parse(QStringLiteral("RetroArch::/roms/Game: Two (USA).zip"));
  QCOMPARE(retro.runner, QString{});
  QCOMPARE(retro.appId, QStringLiteral("/roms/Game: Two (USA).zip"));
  QVERIFY(!LaunchKey::parse(QStringLiteral("Steam")).isValid());
  QVERIFY(!LaunchKey::parse(QStringLiteral("Steam:620")).isValid());
  QVERIFY(!LaunchKey::parse(QStringLiteral("::620")).isValid());

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  MockGameModel games(nullptr, 3, true);
  UnifiedGameModel unified(directory.path() + QStringLiteral("/library.sqlite3"));
  unified.addSourceModel(&games);
  int row = -1;
  const QVariantMap found =
      PlayRequest::findInstallation(unified, LaunchKey::parse(QStringLiteral("demo::demo-1")), &row);
  QCOMPARE(row, 1);
  QCOMPARE(found.value(QStringLiteral("appId")).toString(), QStringLiteral("demo-1"));
  QCOMPARE(found.value(QStringLiteral("title")).toString(),
           unified.data(unified.index(1, 0), GameRoles::Title).toString());
  QVERIFY(PlayRequest::findInstallation(unified, LaunchKey::parse(QStringLiteral("Demo::nope")),
                                        &row)
              .isEmpty());
  QCOMPARE(row, -1);

  DelayedSteamModel delayedSource;
  UnifiedGameModel delayedUnified(QStringLiteral(":memory:"));
  delayedUnified.addSourceModel(&delayedSource);
  const LaunchKey delayedKey = LaunchKey::parse(QStringLiteral("Steam::620"));
  QTimer::singleShot(20, &delayedSource, [&delayedSource] { delayedSource.publish(); });
  QVERIFY(PlayRequest::waitForInstallation(delayedUnified, delayedKey, 1000));
  QCOMPARE(PlayRequest::findInstallation(delayedUnified, delayedKey, &row)
               .value(QStringLiteral("title"))
               .toString(),
           QStringLiteral("Portal 2"));

  GameLauncher launcher;
  QString error;
  QVERIFY(!PlayRequest::perform(unified, launcher, LaunchKey::parse(QStringLiteral("Steam::demo-0")),
                                &error));
  QVERIFY(error.contains(QStringLiteral("not installed")));
  QVERIFY(!PlayRequest::perform(unified, launcher, LaunchKey::parse(QStringLiteral("Demo::demo-1")),
                                &error));
  QCOMPARE(error, QStringLiteral("Demo games cannot be launched yet."));
  QVERIFY(!PlayRequest::perform(unified, launcher, LaunchKey::parse(QStringLiteral("bad")), &error));
  QVERIFY(error.contains(QStringLiteral("Steam::620")));
}

void CoreTests::homeButtonSettingAndRetroArchMenuOverride() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString configPath = directory.filePath(QStringLiteral("config.toml"));
  {
    AppSettings settings(configPath);
    QVERIFY(settings.homeButtonOpensGuide());
    QVERIFY(AppSettings::homeButtonOpensGuideAt(configPath)); // no file yet
    settings.setHomeButtonOpensGuide(false);
    QVERIFY(!AppSettings::homeButtonOpensGuideAt(configPath));
  }
  QVERIFY(!AppSettings(configPath).homeButtonOpensGuide());

  const auto write = [](const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
  };
  const auto read = [](const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
  };
  const QString source = directory.filePath(QStringLiteral("system-autoconfig"));
  QVERIFY(QDir().mkpath(source + QStringLiteral("/udev")));
  QVERIFY(write(source + QStringLiteral("/udev/Xbox 360 pad.cfg"),
                "input_device = \"Microsoft X-Box 360 pad\"\ninput_menu_toggle_btn = \"8\"\ninput_a_btn = \"0\"\n"));
  const RetroArchHome::Paths paths{directory.filePath(QStringLiteral("retroarch.cfg")),
                                   directory.filePath(QStringLiteral("cache/home.cfg")),
                                   directory.filePath(QStringLiteral("data/marker")),
                                   directory.filePath(QStringLiteral("cache/autoconfig")),
                                   directory.filePath(QStringLiteral("missing-autoconfig"))};
  const QByteArray chosen = "joypad_autoconfig_dir = \"" + source.toUtf8() + "\"";
  // Every port reads the profiles' menu bind; the copy leaves those binds out.
  QVERIFY(write(paths.config, "video_driver = \"vulkan\"\n" + chosen + "\n"));
  QCOMPARE(RetroArchHome::prepare(paths), paths.override);
  QCOMPARE(read(paths.override), "joypad_autoconfig_dir = \"" + paths.profiles.toUtf8() + "\"\ninput_menu_toggle_gamepad_combo = \"2\"\n");
  QCOMPARE(read(paths.profiles + QStringLiteral("/udev/Xbox 360 pad.cfg")),
           QByteArray("input_device = \"Microsoft X-Box 360 pad\"\ninput_a_btn = \"0\"\n"));
  // RetroArch saves the appended value on exit; the next launch still copies the original.
  QVERIFY(write(paths.config, "video_driver = \"vulkan\"\njoypad_autoconfig_dir = \"" + paths.profiles.toUtf8() + "\"\n"));
  QCOMPARE(RetroArchHome::prepare(paths), paths.override);
  RetroArchHome::repair(paths);
  QCOMPARE(read(paths.config), "video_driver = \"vulkan\"\n" + chosen + "\n");
  QVERIFY(!QFileInfo::exists(paths.marker));
  // The menu combo it saved goes back to how it was set.
  QVERIFY(write(paths.config, "input_menu_toggle_gamepad_combo = \"0\"\n" + chosen + "\n"));
  QCOMPARE(RetroArchHome::prepare(paths), paths.override);
  QVERIFY(write(paths.config, "input_menu_toggle_gamepad_combo = \"2\"\njoypad_autoconfig_dir = \"" + paths.profiles.toUtf8() + "\"\n"));
  RetroArchHome::repair(paths);
  QCOMPARE(read(paths.config), "input_menu_toggle_gamepad_combo = \"0\"\n" + chosen + "\n");
  // A combo the user chose stands: only the profiles are appended.
  QVERIFY(write(paths.config, "input_menu_toggle_gamepad_combo = \"4\"\n" + chosen + "\n"));
  QCOMPARE(RetroArchHome::prepare(paths), paths.override);
  QCOMPARE(read(paths.override), "joypad_autoconfig_dir = \"" + paths.profiles.toUtf8() + "\"\n");
  RetroArchHome::repair(paths);
  // It saves a path in the home folder as ~/...; that is still the copy.
  {
    const QByteArray previousHome = qgetenv("HOME");
    const auto restoreHome = qScopeGuard([&] { qputenv("HOME", previousHome); });
    qputenv("HOME", directory.path().toUtf8());
    QCOMPARE(RetroArchHome::prepare(paths), paths.override);
    QVERIFY(write(paths.config, "joypad_autoconfig_dir = \"~/cache/autoconfig\"\n"));
    QCOMPARE(RetroArchHome::prepare(paths), paths.override); // its source is still the original
    QCOMPARE(read(paths.profiles + QStringLiteral("/udev/Xbox 360 pad.cfg")),
             QByteArray("input_device = \"Microsoft X-Box 360 pad\"\ninput_a_btn = \"0\"\n"));
    RetroArchHome::repair(paths);
    QCOMPARE(read(paths.config), chosen + "\n");
    QVERIFY(!QFileInfo::exists(paths.marker));
  }
  // Without the setting, the copy is of the profiles RetroArch uses by default.
  RetroArchHome::Paths unset = paths;
  unset.fallbackProfiles = source;
  QVERIFY(write(paths.config, "video_driver = \"vulkan\"\n"));
  QCOMPARE(RetroArchHome::prepare(unset), paths.override);
  QVERIFY(write(paths.config, "video_driver = \"vulkan\"\njoypad_autoconfig_dir = \"" + paths.profiles.toUtf8() + "\"\n"));
  RetroArchHome::repair(unset);
  QCOMPARE(read(paths.config), QByteArray("video_driver = \"vulkan\"\n"));
  // A newer choice made while RetroArch ran is never reverted.
  QVERIFY(write(paths.config, chosen + "\n"));
  QCOMPARE(RetroArchHome::prepare(paths), paths.override);
  QVERIFY(write(paths.config, "joypad_autoconfig_dir = \"/elsewhere\"\n"));
  RetroArchHome::repair(paths);
  QCOMPARE(read(paths.config), QByteArray("joypad_autoconfig_dir = \"/elsewhere\"\n"));
  QVERIFY(!QFileInfo::exists(paths.marker));
  // No profiles to copy: nothing is appended.
  QVERIFY(write(paths.config, "joypad_autoconfig_dir = \"/no/such/dir\"\n"));
  QVERIFY(RetroArchHome::prepare(paths).isEmpty());
}


void CoreTests::singleInstanceForwardsPlayAndQuitCommands() {
  const QString name = QStringLiteral("omakade-test-") + QUuid::createUuid().toString();
  QVERIFY(!SingleInstance::sendCommand(name, "quit"));
  SingleInstance primary(name);
  QVERIFY(primary.claimOrNotify());
  QSignalSpy plays(&primary, &SingleInstance::playRequested);
  QSignalSpy quits(&primary, &SingleInstance::quitRequested);
  QSignalSpy activations(&primary, &SingleInstance::activationRequested);
  QSignalSpy storageFailures(&primary, &SingleInstance::trackingStorageFailed);
  QVERIFY(SingleInstance::sendCommand(name, "tracking-storage-error"));
  QTRY_COMPARE_WITH_TIMEOUT(storageFailures.size(), 1, 1000);

  QVERIFY(SingleInstance::sendCommand(name, "play Steam::620"));
  QTRY_COMPARE_WITH_TIMEOUT(plays.size(), 1, 1000);
  QCOMPARE(plays.takeFirst().at(0).toString(), QStringLiteral("Steam::620"));
  SingleInstance secondary(name);
  QVERIFY(!secondary.claimOrNotify("play RetroArch::/roms/a b.zip"));
  QTRY_COMPARE_WITH_TIMEOUT(plays.size(), 1, 1000);
  QCOMPARE(plays.takeFirst().at(0).toString(), QStringLiteral("RetroArch::/roms/a b.zip"));
  QVERIFY(SingleInstance::sendCommand(name, "quit"));
  QTRY_COMPARE_WITH_TIMEOUT(quits.size(), 1, 1000);
  QCOMPARE(activations.size(), 0);
}

void CoreTests::singleInstanceSocketIsOwnerOnly() {
  QTemporaryDir runtime;
  QTemporaryDir temp;
  QVERIFY(runtime.isValid() && temp.isValid());
  const QByteArray previousRuntime = qgetenv("XDG_RUNTIME_DIR");
  const QByteArray previousTemp = qgetenv("TMPDIR");
  const auto restore = qScopeGuard([&] {
    if (previousRuntime.isNull()) qunsetenv("XDG_RUNTIME_DIR");
    else qputenv("XDG_RUNTIME_DIR", previousRuntime);
    if (previousTemp.isNull()) qunsetenv("TMPDIR");
    else qputenv("TMPDIR", previousTemp);
  });
  qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
  qputenv("TMPDIR", temp.path().toUtf8());
  const QString socketName = QStringLiteral("omakade-%1").arg(getuid());

  // The socket lives in the runtime dir, never in the shared temp dir, and only its owner
  // can connect to it.
  QCOMPARE(SingleInstance::defaultServerName(), runtime.filePath(socketName));
  QCOMPARE(SessionDatabase::appServerName(), runtime.filePath(socketName));
  {
    SingleInstance primary;
    QVERIFY(primary.claimOrNotify());
    const QFileInfo socket(runtime.filePath(socketName));
    QVERIFY(socket.exists());
    QCOMPARE(socket.ownerId(), getuid());
    const auto others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
                        QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
    QCOMPARE(socket.permissions() & others, QFile::Permissions{});
    QVERIFY(!QFileInfo::exists(temp.filePath(socketName)));
    QSignalSpy quits(&primary, &SingleInstance::quitRequested);
    QVERIFY(SingleInstance::sendCommand({}, "quit"));
    QTRY_COMPARE_WITH_TIMEOUT(quits.size(), 1, 1000);
  }

  // An instance still on the old temp dir socket keeps receiving commands until it restarts.
  QLocalServer legacy;
  QVERIFY(legacy.listen(temp.filePath(socketName)));
  QCOMPARE(SessionDatabase::legacyAppServerName(), temp.filePath(socketName));
  QVERIFY(SingleInstance::sendCommand({}, "quit"));
  QVERIFY(legacy.waitForNewConnection(1000));
  delete legacy.nextPendingConnection();
  SingleInstance secondary;
  QVERIFY(!secondary.claimOrNotify());
  QVERIFY(legacy.waitForNewConnection(1000));
  delete legacy.nextPendingConnection();
  QVERIFY(!QFileInfo::exists(runtime.filePath(socketName)));
  legacy.close();

  // A symlink in the temp dir is never trusted as the old socket, even one that leads to a
  // live server: commands are not sent there and startup claims the private socket.
  QLocalServer elsewhere;
  QVERIFY(elsewhere.listen(temp.filePath(QStringLiteral("elsewhere"))));
  QVERIFY(QFile::link(elsewhere.fullServerName(), temp.filePath(socketName)));
  QVERIFY(SessionDatabase::legacyAppServerName().isEmpty());
  QVERIFY(!SingleInstance::sendCommand({}, "quit"));
  {
    SingleInstance third;
    QVERIFY(third.claimOrNotify());
    QVERIFY(QFileInfo::exists(runtime.filePath(socketName)));
  }
  QVERIFY(!elsewhere.waitForNewConnection(100));
}

void CoreTests::singleInstanceRunsAloneWithoutRuntimeDir() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  // Qt falls back to <temp>/runtime-<user> when XDG_RUNTIME_DIR is unusable, so block both
  // with plain files.
  const passwd* user = getpwuid(geteuid());
  const QString notADir = temp.filePath(QStringLiteral("runtime"));
  const QString fallback =
      temp.filePath(QStringLiteral("runtime-") + QString::fromLocal8Bit(user ? user->pw_name : ""));
  for (const QString& path : {notADir, fallback}) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
  }
  const QByteArray previousRuntime = qgetenv("XDG_RUNTIME_DIR");
  const QByteArray previousTemp = qgetenv("TMPDIR");
  const auto restore = qScopeGuard([&] {
    if (previousRuntime.isNull()) qunsetenv("XDG_RUNTIME_DIR");
    else qputenv("XDG_RUNTIME_DIR", previousRuntime);
    if (previousTemp.isNull()) qunsetenv("TMPDIR");
    else qputenv("TMPDIR", previousTemp);
  });
  // With no usable runtime dir the socket name is empty, not a path at the filesystem root,
  // and the app still opens on its own.
  qputenv("XDG_RUNTIME_DIR", notADir.toUtf8());
  qputenv("TMPDIR", temp.path().toUtf8());
  QVERIFY(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation).isEmpty());
  QVERIFY(SessionDatabase::appServerName().isEmpty());
  SingleInstance alone;
  QVERIFY(alone.claimOrNotify());
  QVERIFY(!SingleInstance::sendCommand({}, "activate"));
}

void CoreTests::sunshineIntegrationWritesOnlyItsOwnEntries() {
  // Sunshine splits commands itself, without a shell (#87).
  QCOMPARE(SunshineIntegration::commandArgument(QStringLiteral("/usr/bin/omakade")),
           QStringLiteral("/usr/bin/omakade"));
  QCOMPARE(SunshineIntegration::commandArgument(QStringLiteral("it's")), QStringLiteral("it's"));
  QCOMPARE(SunshineIntegration::commandArgument(QStringLiteral("/opt/my games/omakade")),
           QStringLiteral("\"/opt/my games/omakade\""));
  QCOMPARE(SunshineIntegration::commandArgument(QStringLiteral("say \"hi\"")),
           QStringLiteral("\"say \\\"hi\\\"\""));
  QCOMPARE(SunshineIntegration::commandPrefix(true),
           QStringLiteral("flatpak-spawn --host omakade"));
  const QString nativePrefix = SunshineIntegration::commandPrefix(false);
  QVERIFY(nativePrefix == QStringLiteral("omakade") ||
          nativePrefix.endsWith(QStringLiteral("/omakade")));
  QVERIFY(!nativePrefix.contains(QLatin1Char('\'')));

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString sunshineConfig = directory.path() + QStringLiteral("/sunshine.conf");
  writeFile(sunshineConfig, "output_name = 'DP-2' # streamed monitor\n");
  QCOMPARE(SunshineIntegration::configuredOutputName(sunshineConfig), QStringLiteral("DP-2"));
  const QStringList screens{QStringLiteral("HDMI-A-1"), QStringLiteral("DP-2")};
  QCOMPARE(SunshineIntegration::outputScreenIndex(QStringLiteral("DP-2"), screens), 1);
  QCOMPARE(SunshineIntegration::outputScreenIndex(QStringLiteral("0"), screens), 0);
  QCOMPARE(SunshineIntegration::outputScreenIndex(QString{}, screens), 0);
  QCOMPARE(SunshineIntegration::outputScreenIndex(QStringLiteral("missing"), screens), 0);
  QCOMPARE(SunshineIntegration::outputScreenIndex(QStringLiteral("9"), screens), 0);
  QCOMPARE(SunshineIntegration::outputScreenIndex(QString{}, {}), -1);
  const QString appsPath = directory.path() + QStringLiteral("/apps.json");
  const QByteArray stock = R"({
    "env": {"PATH": "$(PATH):$(HOME)/.local/bin"},
    "apps": [
        {"name": "Desktop", "image-path": "desktop.png"},
        {"name": "Steam Big Picture", "cmd": "", "detached": ["setsid steam steam://open/bigpicture"],
         "image-path": "steam.png", "prep-cmd": [{"do": "", "undo": "setsid steam steam://close/bigpicture"}]}
    ]
})";
  writeFile(appsPath, stock);
  const auto readApps = [&appsPath]() -> QJsonObject {
    QFile file(appsPath);
    if (!file.open(QIODevice::ReadOnly)) {
      return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
  };

  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  MockGameModel games(nullptr, 3, true);
  UnifiedGameModel unified(directory.path() + QStringLiteral("/library.sqlite3"));
  unified.addSourceModel(&games);
  // Same title as the second demo game, from a source without an Installed role.
  const QString sharedTitle = unified.data(unified.index(1, 0), GameRoles::Title).toString();
  const QString coverPath = directory.path() + QStringLiteral("/celeste.jpg");
  QImage cover(300, 450, QImage::Format_RGB32);
  cover.fill(Qt::red);
  QVERIFY(cover.save(coverPath, "JPEG"));
  LauncherOnlyModel lutris(sharedTitle, coverPath);
  unified.addSourceModel(&lutris);
  const QString imageRoot = directory.path() + QStringLiteral("/images");
  SunshineIntegration sunshine(&unified, &settings, appsPath, imageRoot);
  QVERIFY(sunshine.detected());
  QVERIFY(!sunshine.restartNeeded());
  QCOMPARE(readApps().value(QStringLiteral("apps")).toArray().size(), 2);
  // The export runs on a worker thread; wait for it before reading the file.
  const auto settle = [&sunshine] { QTRY_VERIFY_WITH_TIMEOUT(!sunshine.busy(), 10000); };

  // The uninstalled first demo game stays out; the two installed demo games and the
  // launcher game (no Installed role) become apps.
  settings.setSunshineGameApps(true);
  settle();
  QJsonObject document = readApps();
  QJsonArray apps = document.value(QStringLiteral("apps")).toArray();
  QCOMPARE(apps.size(), 5);
  QCOMPARE(apps.at(0).toObject().value(QStringLiteral("name")).toString(),
           QStringLiteral("Desktop"));
  QCOMPARE(apps.at(1).toObject().value(QStringLiteral("prep-cmd")).toArray().size(), 1);
  QCOMPARE(document.value(QStringLiteral("env")).toObject().value(QStringLiteral("PATH")).toString(),
           QStringLiteral("$(PATH):$(HOME)/.local/bin"));
  const QJsonObject firstGame = apps.at(2).toObject();
  QCOMPARE(firstGame.value(QStringLiteral("omakade")).toString(), QStringLiteral("Demo::demo-1"));
  QCOMPARE(firstGame.value(QStringLiteral("cmd")).toString(), QString{});
  QCOMPARE(firstGame.value(QStringLiteral("detached")).toArray().at(0).toString(),
           SunshineIntegration::commandPrefix(false) + QStringLiteral(" --play Demo::demo-1"));
  QVERIFY(!firstGame.contains(QStringLiteral("image-path")));
  // Two stores share a title, so both names carry their source.
  QCOMPARE(firstGame.value(QStringLiteral("name")).toString(), sharedTitle + QStringLiteral(" (Demo)"));
  const QJsonObject lutrisGame = apps.at(4).toObject();
  QCOMPARE(lutrisGame.value(QStringLiteral("name")).toString(),
           sharedTitle + QStringLiteral(" (Lutris)"));
  QCOMPARE(lutrisGame.value(QStringLiteral("omakade")).toString(), QStringLiteral("Lutris::celeste"));
  const QString boxArt = lutrisGame.value(QStringLiteral("image-path")).toString();
  QVERIFY(boxArt.startsWith(imageRoot));
  QCOMPARE(QImage(boxArt).size(), QSize(600, 800));
  QCOMPARE(apps.at(3).toObject().value(QStringLiteral("name")).toString(),
           unified.data(unified.index(2, 0), GameRoles::Title).toString());
  QCOMPARE(sunshine.exportedGames(), 3);
  QVERIFY(sunshine.restartNeeded());
  QVERIFY(QFileInfo::exists(appsPath + QStringLiteral(".omakade-backup")));

  settings.setSunshineOmakadeApp(true);
  settle();
  apps = readApps().value(QStringLiteral("apps")).toArray();
  QCOMPARE(apps.size(), 6);
  const QJsonObject omakade = apps.at(2).toObject();
  QCOMPARE(omakade.value(QStringLiteral("name")).toString(), QStringLiteral("Omakade"));
  QCOMPARE(omakade.value(QStringLiteral("detached")).toArray().at(0).toString(),
           nativePrefix);
  QCOMPARE(omakade.value(QStringLiteral("prep-cmd"))
               .toArray()
               .at(0)
               .toObject()
               .value(QStringLiteral("undo"))
               .toString(),
           nativePrefix + QStringLiteral(" --quit"));

  // A second sync with nothing changed leaves the file alone, even though Sunshine's own
  // formatting differs from Qt's.
  writeFile(appsPath, QJsonDocument(readApps()).toJson(QJsonDocument::Compact));
  const QDateTime before = QFileInfo(appsPath).lastModified();
  QVERIFY(sunshine.sync());
  settle();
  QCOMPARE(readApps().value(QStringLiteral("apps")).toArray().size(), 6);
  QCOMPARE(QFileInfo(appsPath).lastModified(), before);
  QCOMPARE(sunshine.statusText(), QStringLiteral("Sunshine app list is up to date"));

  // A linked game's exported launch target follows its saved default.
  QVERIFY(unified.linkGames(1, QStringLiteral("Lutris"), QString{}, QStringLiteral("celeste")));
  QVERIFY(unified.setPreferredInstallation(1, QStringLiteral("Lutris"), QString{},
                                           QStringLiteral("celeste")));
  QVERIFY(sunshine.sync());
  settle();
  apps = readApps().value(QStringLiteral("apps")).toArray();
  QCOMPARE(apps.size(), 5);
  bool exportedPreferred = false;
  for (const QJsonValue& value : apps) {
    const QString key = value.toObject().value(QStringLiteral("omakade")).toString();
    QVERIFY(key != QStringLiteral("Demo::demo-1"));
    if (key == QStringLiteral("Lutris::celeste")) {
      exportedPreferred = true;
    }
  }
  QVERIFY(exportedPreferred);

  settings.setSunshineGameApps(false);
  settings.setSunshineOmakadeApp(false);
  settle();
  apps = readApps().value(QStringLiteral("apps")).toArray();
  QCOMPARE(apps.size(), 2);
  QCOMPARE(apps.at(1).toObject().value(QStringLiteral("name")).toString(),
           QStringLiteral("Steam Big Picture"));
  QCOMPARE(sunshine.exportedGames(), 0);
  QVERIFY(QDir(imageRoot).entryList({QStringLiteral("*.png")}, QDir::Files).isEmpty());
}

void CoreTests::secondInstanceRequestsActivation() {
  const QString name = QStringLiteral("omakade-test-") + QUuid::createUuid().toString();
  SingleInstance primary(name);
  QVERIFY(primary.claimOrNotify());
  QSignalSpy activation(&primary, &SingleInstance::activationRequested);

  SingleInstance secondary(name);
  QVERIFY(!secondary.claimOrNotify());
  QTRY_COMPARE_WITH_TIMEOUT(activation.size(), 1, 1000);
}

void CoreTests::couchCursorFollowsInputMode() {
  QWindow window;
  window.setProperty("couchMode", false);
  CouchCursorManager cursor(&window, 30);

  QVERIFY(!cursor.cursorHidden());
  window.setProperty("couchMode", true);
  cursor.syncCouchMode();
  QVERIFY(!cursor.cursorHidden());
  QTRY_VERIFY_WITH_TIMEOUT(cursor.cursorHidden(), 250);

  QMouseEvent move(QEvent::MouseMove, QPointF(20, 20), QPointF(20, 20), Qt::NoButton, Qt::NoButton,
                   Qt::NoModifier);
  QCoreApplication::sendEvent(&window, &move);
  QVERIFY(!cursor.cursorHidden());

  cursor.navigationActivity();
  QVERIFY(cursor.cursorHidden());

  QMouseEvent stationaryMove(QEvent::MouseMove, QPointF(20, 20), QPointF(20, 20), Qt::NoButton,
                             Qt::NoButton, Qt::NoModifier);
  QCoreApplication::sendEvent(&window, &stationaryMove);
  QVERIFY(cursor.cursorHidden());

  QMouseEvent secondMove(QEvent::MouseMove, QPointF(24, 20), QPointF(24, 20), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
  QCoreApplication::sendEvent(&window, &secondMove);
  QVERIFY(!cursor.cursorHidden());

  QKeyEvent keyPress(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
  QCoreApplication::sendEvent(&window, &keyPress);
  QVERIFY(cursor.cursorHidden());

  window.setProperty("couchMode", false);
  cursor.syncCouchMode();
  QVERIFY(!cursor.cursorHidden());
  QTest::qWait(60);
  QVERIFY(!cursor.cursorHidden());
}

void CoreTests::textFieldsDeclareControllerEntry() {
  const QString root = QDir(QString::fromUtf8(OMAKADE_SOURCE_DIR)).filePath("qml");
  QVERIFY2(QDir(root).exists(), qPrintable(root));
  QDirIterator files(root, {"*.qml"}, QDir::Files, QDirIterator::Subdirectories);
  int fields = 0;
  while (files.hasNext()) {
    QFile file(files.next());
    if (QFileInfo(file.fileName()).fileName() == QStringLiteral("ThemedTextField.qml"))
      continue;
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString source = QString::fromUtf8(file.readAll());
    QString structural = source;
    // Mask strings and comments without changing offsets, so nested objects can be counted.
    const QRegularExpression literals(R"re("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|//[^\n]*|/\*[\s\S]*?\*/)re");
    auto ignored = literals.globalMatch(source);
    while (ignored.hasNext()) {
      const auto match = ignored.next();
      structural.replace(match.capturedStart(), match.capturedLength(), QString(match.capturedLength(), ' '));
    }
    auto matches = QRegularExpression("\\b(?:ThemedTextField|TextField)\\s*\\{")
                       .globalMatch(structural);
    while (matches.hasNext()) {
      const auto match = matches.next();
      int end = match.capturedEnd(), depth = 1;
      for (; end < structural.size() && depth; ++end) {
        if (structural.at(end) == '{') ++depth;
        if (structural.at(end) == '}') --depth;
      }
      QCOMPARE(depth, 0);
      const QString body = source.mid(match.capturedEnd(), end - match.capturedEnd());
      const QByteArray location = file.fileName().toUtf8() + ": " + body.left(100).toUtf8();
      QVERIFY2(body.contains("controllerNavigation:") &&
                   !body.contains(QRegularExpression("controllerNavigation:\\s*false\\b")), location);
      QVERIFY2(body.contains("Keys.onReturnPressed:"), location);
      QVERIFY2(body.contains("Keys.onEnterPressed:"), location);
      ++fields;
    }
  }
  QVERIFY(fields >= 21);
}

void CoreTests::externalMetadataTextIsPlain() {
  // Text defaults to AutoText, which renders a title holding markup as rich text and fetches
  // any <img> it names. Titles come from RomM, Steam and other sources, so they must be plain.
  const QString root = QDir(QString::fromUtf8(OMAKADE_SOURCE_DIR)).filePath("qml");
  QVERIFY2(QDir(root).exists(), qPrintable(root));
  // Every bound Text in these files shows library data or passes it through.
  const QStringList wholeFiles{"screens/HomeScreen.qml", "screens/StatsScreen.qml",
                               "components/GlassButton.qml", "components/ActionMenu.qml",
                               "components/LaunchingScreen.qml"};
  const QRegularExpression metadata(
      R"re((?i:title)|\.name\b|suggestionReason|\bcaption\b|subtitle|rarest|toast\.message)re");
  const QRegularExpression literals(R"re("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|//[^\n]*|/\*[\s\S]*?\*/)re");
  const QRegularExpression textBinding(R"re((?<![\w.])text\s*:\s*)re");
  const QRegularExpression plainFormat(R"re(textFormat\s*:\s*Text\.PlainText\b)re");
  const QRegularExpression literalOnly(R"re(^"[^"]*"$)re");
  QDirIterator files(root, {"*.qml"}, QDir::Files, QDirIterator::Subdirectories);
  int checked = 0, homeChecked = 0;
  while (files.hasNext()) {
    QFile file(files.next());
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString relative = QDir(root).relativeFilePath(file.fileName());
    const QString source = QString::fromUtf8(file.readAll());
    QString structural = source;
    auto ignored = literals.globalMatch(source);
    while (ignored.hasNext()) {
      const auto match = ignored.next();
      structural.replace(match.capturedStart(), match.capturedLength(), QString(match.capturedLength(), ' '));
    }
    auto matches = QRegularExpression(R"re((?<![\w.])Text\s*\{)re").globalMatch(structural);
    while (matches.hasNext()) {
      const auto match = matches.next();
      int end = match.capturedEnd(), depth = 1;
      for (; end < structural.size() && depth; ++end) {
        if (structural.at(end) == '{') ++depth;
        if (structural.at(end) == '}') --depth;
      }
      QCOMPARE(depth, 0);
      // Keep only the Text's own properties, not those of objects nested in it.
      QString own = source.mid(match.capturedEnd(), end - 1 - match.capturedEnd());
      depth = 0;
      for (int i = 0; i < own.size(); ++i) {
        const QChar c = structural.at(match.capturedEnd() + i);
        if (c == '{') ++depth;
        if (depth > 0) own[i] = ' ';
        if (c == '}') --depth;
      }
      const auto binding = textBinding.match(own);
      if (!binding.hasMatch()) continue;
      int stop = binding.capturedEnd();
      for (; stop < own.size() && own.at(stop) != ';'; ++stop) {
        if (own.at(stop) != '\n') continue;
        const QString rest = own.mid(stop + 1).trimmed();
        if (rest.isEmpty() || !QStringLiteral("+?:|&").contains(rest.at(0))) break;
      }
      const QString expression = own.mid(binding.capturedEnd(), stop - binding.capturedEnd()).trimmed();
      if (literalOnly.match(expression).hasMatch()) continue;
      if (!wholeFiles.contains(relative) && !metadata.match(expression).hasMatch()) continue;
      const QByteArray location = relative.toUtf8() + ":" +
          QByteArray::number(source.left(match.capturedStart()).count('\n') + 1) + ": " +
          expression.left(80).toUtf8();
      QVERIFY2(plainFormat.match(own).hasMatch(), location.constData());
      ++checked;
      if (relative == QStringLiteral("screens/HomeScreen.qml")) ++homeChecked;
    }
  }
  QVERIFY(homeChecked >= 19);
  QVERIFY(checked >= 90);
}

void CoreTests::markupTitleRendersLiterally() {
  QTemporaryDir temp;
  OmarchyTheme theme(temp.filePath("state"), temp.filePath("config"));
  struct Preferences : QQmlPropertyMap {
    Preferences() : QQmlPropertyMap(this, nullptr) {}
  } preferences;
  preferences.insert("reducedMotion", true);
  QQmlEngine engine;
  engine.rootContext()->setContextProperty("Theme", &theme);
  engine.rootContext()->setContextProperty("Preferences", &preferences);
  QQmlComponent component(&engine, QUrl::fromLocalFile(
      QStringLiteral(OMAKADE_SOURCE_DIR "/qml/components/GlassButton.qml")));
  const auto labelWidth = [&](const QString& title) -> qreal {
    QScopedPointer<QObject> button(component.createWithInitialProperties({{"text", title}}));
    if (!button) {
      qWarning() << component.errorString();
      return -1;
    }
    QTest::qWait(50);
    const auto children = button->findChildren<QObject*>();
    for (QObject* child : children) {
      if (QByteArray(child->metaObject()->className()).startsWith("QQuickText") &&
          child->property("text").toString() == title)
        return child->property("implicitWidth").toReal();
    }
    return -1;
  };
  // A title that only wraps itself in markup must take the room of its literal characters.
  const qreal plain = labelWidth(QStringLiteral("Wide"));
  const qreal markup = labelWidth(QStringLiteral("<b></b>Wide"));
  QVERIFY(plain > 0);
  QVERIFY2(markup > plain * 1.5, qPrintable(QString("%1 vs %2").arg(markup).arg(plain)));
  // An image tag must show as its literal characters too, not as an image plus a short name.
  const qreal game = labelWidth(QStringLiteral("Game"));
  const qreal image = labelWidth(QStringLiteral("<img src=\"http://127.0.0.1:9/track.png\">Game"));
  QVERIFY(game > 0);
  QVERIFY2(image > game * 4, qPrintable(QString("%1 vs %2").arg(image).arg(game)));
}

void CoreTests::countLabelsUseSingularForOne() {
  // Count labels such as the library toolbar's read "1 GAME", not "1 GAMES".
  QQmlEngine engine;
  QQmlComponent component(&engine);
  component.setData(R"qml(import QtQml
import "Counts.js" as Counts
QtObject {
  property string one: Counts.text(1, "GAME", "GAMES")
  property string none: Counts.text(0, "GAME", "GAMES")
  property string many: Counts.text(12, "game")
  property string single: Counts.text(1, "older backup")
  property string missing: Counts.text(undefined, "report")
  property string scanOne: Counts.inStatus("Imported 1 installed game(s)")
  property string scanMany: Counts.inStatus("Imported 32 installed game(s) with warnings")
  property string scanNamed: Counts.inStatus("Found 3 Xodus Nexus game(s)")
  property string scanDigitName: Counts.inStatus("Imported 1 PCSX2 game(s)")
  property string scanDigitNameToo: Counts.inStatus("Imported 1 RPCS3 game(s)")
  property string scanDigitNameMany: Counts.inStatus("Imported 32 PCSX2 game(s)")
  property string scanPlain: Counts.inStatus("Steam was not found")
})qml",
                    QUrl::fromLocalFile(QStringLiteral(OMAKADE_SOURCE_DIR "/qml/components/")));
  QScopedPointer<QObject> labels(component.create());
  QVERIFY2(labels, qPrintable(component.errorString()));
  QCOMPARE(labels->property("one").toString(), QString("1 GAME"));
  QCOMPARE(labels->property("none").toString(), QString("0 GAMES"));
  QCOMPARE(labels->property("many").toString(), QString("12 games"));
  QCOMPARE(labels->property("single").toString(), QString("1 older backup"));
  QCOMPARE(labels->property("missing").toString(), QString("0 reports"));
  // Source scan results in Settings > Sources read the same way.
  QCOMPARE(labels->property("scanOne").toString(), QString("Imported 1 installed game"));
  QCOMPARE(labels->property("scanMany").toString(),
           QString("Imported 32 installed games with warnings"));
  QCOMPARE(labels->property("scanNamed").toString(), QString("Found 3 Xodus Nexus games"));
  // A digit in the source name is not the count.
  QCOMPARE(labels->property("scanDigitName").toString(), QString("Imported 1 PCSX2 game"));
  QCOMPARE(labels->property("scanDigitNameToo").toString(), QString("Imported 1 RPCS3 game"));
  QCOMPARE(labels->property("scanDigitNameMany").toString(), QString("Imported 32 PCSX2 games"));
  QCOMPARE(labels->property("scanPlain").toString(), QString("Steam was not found"));

  // The labels themselves go through the helper rather than gluing a plural to the count.
  const QString root = QDir(QString::fromUtf8(OMAKADE_SOURCE_DIR)).filePath("qml");
  QFile main(QDir(root).filePath("Main.qml"));
  QVERIFY(main.open(QIODevice::ReadOnly));
  QVERIFY(QString::fromUtf8(main.readAll())
              .contains(R"(Counts.text(libraryView.count, "GAME", "GAMES"))"));
  QFile settings(QDir(root).filePath("components/SettingsPanel.qml"));
  QVERIFY(settings.open(QIODevice::ReadOnly));
  QVERIFY(QString::fromUtf8(settings.readAll()).contains(QStringLiteral("Counts.inStatus(sourceRow.sourceStatus)")));
  const QRegularExpression gluedPlural(R"re([cC]ount\b[^"\n]{0,8}\+\s*"\s+[A-Za-z][A-Za-z ]*[sS]")re");
  QDirIterator files(root, {"*.qml"}, QDir::Files, QDirIterator::Subdirectories);
  while (files.hasNext()) {
    QFile file(files.next());
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto match = gluedPlural.match(QString::fromUtf8(file.readAll()));
    QVERIFY2(!match.hasMatch(), qPrintable(file.fileName() + ": " + match.captured()));
  }
}

void CoreTests::virtualControllerConnectsAndMapsPrimaryButton() {
  QVERIFY(SDL_Init(SDL_INIT_GAMEPAD));
  SDL_VirtualJoystickDesc description;
  SDL_INIT_INTERFACE(&description);
  description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  description.naxes = SDL_GAMEPAD_AXIS_COUNT;
  description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  description.button_mask = (1U << SDL_GAMEPAD_BUTTON_SOUTH) | (1U << SDL_GAMEPAD_BUTTON_WEST) |
                            (1U << SDL_GAMEPAD_BUTTON_NORTH) | (1U << SDL_GAMEPAD_BUTTON_DPAD_UP) |
                            (1U << SDL_GAMEPAD_BUTTON_DPAD_DOWN) |
                            (1U << SDL_GAMEPAD_BUTTON_DPAD_LEFT) |
                            (1U << SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  description.axis_mask = (1U << SDL_GAMEPAD_AXIS_LEFTX) | (1U << SDL_GAMEPAD_AXIS_LEFTY);
  description.name = "Omakade test controller";
  const SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
  QVERIFY2(id != 0, SDL_GetError());

  // A real controller may be in use while the offscreen suite runs.
  std::atomic<SDL_JoystickID> testControllerId{id};
  SDL_SetEventFilter([](void* context, SDL_Event* event) {
    const auto allowed = static_cast<std::atomic<SDL_JoystickID>*>(context)->load();
    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
        event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
      return event->gbutton.which == allowed;
    }
    if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
      return event->gaxis.which == allowed;
    }
    return true;
  }, &testControllerId);
  const auto clearEventFilter = qScopeGuard([] { SDL_SetEventFilter(nullptr, nullptr); });

  ControllerInput controller;
  controller.start();
  QTRY_VERIFY_WITH_TIMEOUT(controller.connected(), 1000);
  const int connectedCount = controller.controllerCount();
  QSignalSpy accepts(&controller, &ControllerInput::acceptRequested);
  QSignalSpy backs(&controller, &ControllerInput::backRequested);
  QSignalSpy focusDirections(&controller, &ControllerInput::focusDirectionRequested);
  QSignalSpy favorites(&controller, &ControllerInput::favoriteRequested);
  QSignalSpy toolbar(&controller, &ControllerInput::toolbarRequested);
  QSignalSpy starts(&controller, &ControllerInput::startRequested);
  SDL_Joystick* joystick = SDL_OpenJoystick(id);
  QVERIFY(joystick != nullptr);
  QVERIFY(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
  SDL_UpdateJoysticks();
  QTRY_VERIFY_WITH_TIMEOUT(!accepts.isEmpty(), 1000);
  QCOMPARE(accepts.size(), 1);

  char* originalMapping = SDL_GetGamepadMappingForID(id);
  QVERIFY(originalMapping != nullptr);
  const QByteArray original(originalMapping);
  SDL_free(originalMapping);
  QString mapping = QString::fromUtf8(original);
  mapping.remove(QRegularExpression("type:[^,]*,?"));
  const QByteArray nintendo = mapping.toUtf8() + ",type:" +
      SDL_GetGamepadStringForType(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO) + ",";
  QVERIFY(SDL_SetGamepadMapping(id, nintendo.constData()));
  QTest::qWait(50);
  accepts.clear();
  backs.clear();
  SDL_Event face{};
  face.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  face.gbutton.which = id;
  face.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  QVERIFY(SDL_PushEvent(&face));
  QTRY_COMPARE_WITH_TIMEOUT(backs.size(), 1, 1000);
  QCOMPARE(controller.primaryGlyph(), QStringLiteral("A"));
  QCOMPARE(controller.backGlyph(), QStringLiteral("B"));
  QCOMPARE(controller.favoriteGlyph(), QStringLiteral("X"));
  QCOMPARE(controller.toolbarGlyph(), QStringLiteral("Y"));
  accepts.clear();
  backs.clear();
  face.gbutton.button = SDL_GAMEPAD_BUTTON_EAST;
  QVERIFY(SDL_PushEvent(&face));
  QTRY_VERIFY_WITH_TIMEOUT(!accepts.isEmpty(), 1000);
  QCOMPARE(accepts.size(), 1);
  face.gbutton.button = SDL_GAMEPAD_BUTTON_NORTH;
  QVERIFY(SDL_PushEvent(&face));
  QTRY_COMPARE_WITH_TIMEOUT(favorites.size(), 1, 1000);
  face.gbutton.button = SDL_GAMEPAD_BUTTON_WEST;
  QVERIFY(SDL_PushEvent(&face));
  QTRY_COMPARE_WITH_TIMEOUT(toolbar.size(), 1, 1000);
  QVERIFY(SDL_SetGamepadMapping(id, original.constData()));
  favorites.clear();
  toolbar.clear();

  face.gbutton.button = SDL_GAMEPAD_BUTTON_START;
  QVERIFY(SDL_PushEvent(&face));
  QTRY_COMPARE_WITH_TIMEOUT(starts.size(), 1, 1000);

  SDL_Event favorite{};
  favorite.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  favorite.gbutton.which = id;
  favorite.gbutton.button = SDL_GAMEPAD_BUTTON_WEST;
  QVERIFY(SDL_PushEvent(&favorite));
  QTRY_COMPARE_WITH_TIMEOUT(favorites.size(), 1, 1000);

  SDL_Event controls{};
  controls.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  controls.gbutton.which = id;
  controls.gbutton.button = SDL_GAMEPAD_BUTTON_NORTH;
  QVERIFY(SDL_PushEvent(&controls));
  QTRY_COMPARE_WITH_TIMEOUT(toolbar.size(), 1, 1000);
  QCOMPARE(controller.favoriteGlyph(), QStringLiteral("X"));
  QCOMPARE(controller.toolbarGlyph(), QStringLiteral("Y"));

  accepts.clear();
  backs.clear();
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 20000));
  SDL_UpdateJoysticks();
  QTRY_VERIFY_WITH_TIMEOUT(!focusDirections.isEmpty(), 1000);
  QCOMPARE(focusDirections.first().at(0).toInt(), static_cast<int>(Qt::Key_Right));
  focusDirections.clear();

  accepts.clear();
  backs.clear();
  controller.setFocusNavigation(true);
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0));
  SDL_UpdateJoysticks();
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, -20000));
  SDL_UpdateJoysticks();
  QTRY_VERIFY_WITH_TIMEOUT(!focusDirections.isEmpty(), 1000);
  QCOMPARE(focusDirections.first().at(0).toInt(), static_cast<int>(Qt::Key_Left));
  QVERIFY(accepts.isEmpty());
  QVERIFY(backs.isEmpty());

  focusDirections.clear();
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0));
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, -20000));
  SDL_UpdateJoysticks();
  QTRY_VERIFY_WITH_TIMEOUT(!focusDirections.isEmpty(), 1000);
  QCOMPARE(focusDirections.first().at(0).toInt(), static_cast<int>(Qt::Key_Up));

  focusDirections.clear();
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, 0));
  SDL_UpdateJoysticks();
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, 20000));
  SDL_UpdateJoysticks();
  QTRY_VERIFY_WITH_TIMEOUT(!focusDirections.isEmpty(), 1000);
  QCOMPARE(focusDirections.first().at(0).toInt(), static_cast<int>(Qt::Key_Down));

  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, 0));
  SDL_UpdateJoysticks();
  QTest::qWait(30);
  focusDirections.clear();
  SDL_Event dpadDown{};
  dpadDown.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  dpadDown.gbutton.which = id;
  dpadDown.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
  QVERIFY(SDL_PushEvent(&dpadDown));
  QTRY_VERIFY_WITH_TIMEOUT(focusDirections.size() >= 3, 700);
  for (const QList<QVariant>& direction : std::as_const(focusDirections)) {
    QCOMPARE(direction.at(0).toInt(), static_cast<int>(Qt::Key_Right));
  }

  SDL_Event dpadUp{};
  dpadUp.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
  dpadUp.gbutton.which = id;
  dpadUp.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
  QVERIFY(SDL_PushEvent(&dpadUp));
  QTest::qWait(50);
  const qsizetype directionsAfterRelease = focusDirections.size();
  QTest::qWait(300);
  QCOMPARE(focusDirections.size(), directionsAfterRelease);

  focusDirections.clear();
  dpadDown.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_LEFT;
  QVERIFY(SDL_PushEvent(&dpadDown));
  QTRY_VERIFY_WITH_TIMEOUT(focusDirections.size() >= 3, 700);
  for (const QList<QVariant>& direction : std::as_const(focusDirections)) {
    QCOMPARE(direction.at(0).toInt(), static_cast<int>(Qt::Key_Left));
  }
  dpadUp.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_LEFT;
  QVERIFY(SDL_PushEvent(&dpadUp));
  QTest::qWait(50);
  const qsizetype leftDirectionsAfterRelease = focusDirections.size();
  QTest::qWait(300);
  QCOMPARE(focusDirections.size(), leftDirectionsAfterRelease);

  // Losing focus must cancel held navigation and suppress every controller action.
  QVERIFY(SDL_PushEvent(&dpadDown));
  QTRY_VERIFY_WITH_TIMEOUT(focusDirections.size() > leftDirectionsAfterRelease, 700);
  controller.setInputEnabled(false);
  accepts.clear();
  backs.clear();
  focusDirections.clear();
  favorites.clear();
  toolbar.clear();
  for (int button : {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                     SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_WEST,
                     SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}) {
    SDL_Event backgroundButton{};
    backgroundButton.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    backgroundButton.gbutton.which = id;
    backgroundButton.gbutton.button = button;
    QVERIFY(SDL_PushEvent(&backgroundButton));
  }
  QVERIFY(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 20000));
  SDL_UpdateJoysticks();
  QTest::qWait(400);
  QVERIFY(accepts.isEmpty());
  QVERIFY(backs.isEmpty());
  QVERIFY(focusDirections.isEmpty());
  QVERIFY(favorites.isEmpty());
  QVERIFY(toolbar.isEmpty());

  // Input already queued on return must not be replayed, nor may an old hold resume.
  QVERIFY(SDL_PushEvent(&favorite));
  controller.setInputEnabled(true);
  QTest::qWait(350);
  QVERIFY(accepts.isEmpty());
  QVERIFY(backs.isEmpty());
  QVERIFY(focusDirections.isEmpty());
  QVERIFY(favorites.isEmpty());
  QVERIFY(toolbar.isEmpty());
  QVERIFY(SDL_PushEvent(&favorite));
  QTRY_COMPARE_WITH_TIMEOUT(favorites.size(), 1, 1000);

  // A launcher's window shown over Game Mode takes the controller as a pointer: B asks for
  // the Starting screen back, and nothing reaches Omakade's own controls.
  QSignalSpy pointerBacks(&controller, &ControllerInput::pointerBackRequested);
  controller.setPointerMode(true);
  controller.setInputEnabled(false);
  favorites.clear();
  SDL_Event pointerBack{};
  pointerBack.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  pointerBack.gbutton.which = id;
  pointerBack.gbutton.button = SDL_GAMEPAD_BUTTON_EAST;
  QVERIFY(SDL_PushEvent(&pointerBack));
  QTRY_COMPARE_WITH_TIMEOUT(pointerBacks.size(), 1, 1000);
  QVERIFY(SDL_PushEvent(&favorite));
  QTest::qWait(100);
  QVERIFY(accepts.isEmpty());
  QVERIFY(backs.isEmpty());
  QVERIFY(favorites.isEmpty());
  // Back in Omakade, B is its own again; with no window shown, the pointer is gone.
  controller.setInputEnabled(true);
  QVERIFY(SDL_PushEvent(&pointerBack));
  QTRY_COMPARE_WITH_TIMEOUT(backs.size(), 1, 1000);
  controller.setPointerMode(false);
  controller.setInputEnabled(false);
  QVERIFY(SDL_PushEvent(&pointerBack));
  QTest::qWait(100);
  QCOMPARE(pointerBacks.size(), 1);
  QCOMPARE(backs.size(), 1);
  controller.setInputEnabled(true);
  // The stick is fine near its dead zone and quick at its edge.
  QCOMPARE(VirtualPointer::step(0, 8), 0.0);
  QCOMPARE(VirtualPointer::step(6000, 8), 0.0);
  QVERIFY(VirtualPointer::step(12000, 8) > 0.0);
  QVERIFY(VirtualPointer::step(12000, 8) < VirtualPointer::step(32767, 8));
  QCOMPARE(VirtualPointer::step(32767, 1000), 1500.0);
  QCOMPARE(VirtualPointer::step(-32768, 1000), -1500.0);
  QCOMPARE(VirtualPointer::step(32767, 0), 0.0);

  SDL_CloseJoystick(joystick);
  SDL_Event removed{};
  removed.type = SDL_EVENT_GAMEPAD_REMOVED;
  removed.gdevice.which = id;
  QVERIFY(SDL_PushEvent(&removed));
  QVERIFY(SDL_DetachVirtualJoystick(id));
  QTRY_COMPARE_WITH_TIMEOUT(controller.controllerCount(), connectedCount - 1, 1000);
  accepts.clear();
  backs.clear();
  QTest::qWait(400);
  QVERIFY(accepts.isEmpty());
  QVERIFY(backs.isEmpty());

  const SDL_JoystickID reconnectedId = SDL_AttachVirtualJoystick(&description);
  QVERIFY2(reconnectedId != 0, SDL_GetError());
  testControllerId.store(reconnectedId);
  QTRY_COMPARE_WITH_TIMEOUT(controller.controllerCount(), connectedCount, 1000);
  SDL_Joystick* reconnectedJoystick = SDL_OpenJoystick(reconnectedId);
  QVERIFY(reconnectedJoystick != nullptr);
  QVERIFY(SDL_SetJoystickVirtualButton(reconnectedJoystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
  SDL_UpdateJoysticks();
  QTRY_VERIFY_WITH_TIMEOUT(!accepts.isEmpty(), 1000);
  QCOMPARE(accepts.size(), 1);
  SDL_CloseJoystick(reconnectedJoystick);
  QVERIFY(SDL_DetachVirtualJoystick(reconnectedId));
  QTRY_COMPARE_WITH_TIMEOUT(controller.controllerCount(), connectedCount - 1, 1000);
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void CoreTests::thousandGameSearchStaysResponsive() {
  MockGameModel games(nullptr, 1000);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QElapsedTimer timer;
  timer.start();
  for (int index = 0; index < 100; ++index) {
    library.setSearchText(QString::number(index));
    (void)library.rowCount();
  }
  QVERIFY2(timer.elapsed() < 1000,
           qPrintable(QStringLiteral("100 searches took %1 ms").arg(timer.elapsed())));
}

void CoreTests::openingAConsoleDoesNotHangTheLibrary() {
  MockGameModel games(nullptr, 1500);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setConsolePortalsEnabled(true);
  QCOMPARE(library.rowCount(), 1500);
  QElapsedTimer timer;
  timer.start();
  library.setConsoleFilter(QStringLiteral("snes"));
  QVERIFY(library.consoleFilter() == QStringLiteral("snes"));
  QCOMPARE(library.rowCount(), 0);
  QVERIFY2(timer.elapsed() < 250,
           qPrintable(QStringLiteral("opening SNES took %1 ms").arg(timer.elapsed())));
  timer.restart();
  library.setConsoleFilter({});
  QCOMPARE(library.rowCount(), 1500);
  QVERIFY2(timer.elapsed() < 250,
           qPrintable(QStringLiteral("leaving SNES took %1 ms").arg(timer.elapsed())));
}


void CoreTests::pcsx2ScannerImportsCacheGamesAndPlaytime() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/pcsx2");
  const QString flatpakRoot =
      directory.path() + QStringLiteral("/.var/app/net.pcsx2.PCSX2/config/PCSX2");
  createPcsx2Fixture(root);
  createPcsx2Fixture(flatpakRoot, 0);

  const Pcsx2ScanResult result = Pcsx2Scanner::scan({root, flatpakRoot});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.roots, QStringList({root, flatpakRoot}));
  // The same serial appearing in both roots dedupes to the first discovery.
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Crash Twinsanity"));
  QCOMPARE(result.games.constFirst().serial, QStringLiteral("SLUS-20909"));
  QCOMPARE(result.games.constFirst().region, QStringLiteral("NTSC-U"));
  QCOMPARE(result.games.constFirst().playtimeSeconds, 14);
  QCOMPARE(result.games.constFirst().lastPlayed, 1700000500);
  QVERIFY(result.games.constFirst().path.endsWith(QStringLiteral(".iso")));
  QVERIFY(!result.games.constFirst().isElf);
  QVERIFY(!result.games.constFirst().flatpak);

  // A second ROM without a cache entry (never scanned by PCSX2) must not appear.
  writeFile(root + QStringLiteral("/roms/Unscanned (USA).chd"), "rom");
  const Pcsx2ScanResult dropped = Pcsx2Scanner::scan({root});
  QCOMPARE(dropped.games.size(), 1);
}

void CoreTests::pcsx2ModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/pcsx2");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createPcsx2Fixture(root);

  Pcsx2GameModel model(database);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.detectedPaths(), QStringList({root}));
  QVERIFY(model.lastScan() > 0);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("PCSX2"));
  QCOMPARE(model.data(model.index(0), GameRoles::Hours).toInt(), 0);
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());

  Pcsx2GameModel reloaded(database);
  QCOMPARE(reloaded.detectedPaths(), QStringList({root}));
  QCOMPARE(reloaded.lastScan(), model.lastScan());
}

void CoreTests::malformedPcsx2DataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/pcsx2");
  createPcsx2Fixture(root);
  Pcsx2GameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  writeFile(root + QStringLiteral("/cache/gamelist.cache"), "not a cache");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("PCSX2 scan interrupted")));

  // A 0xFFFFFFFF length must be rejected before int narrowing.
  createPcsx2Fixture(root);
  QFile cacheFile(root + QStringLiteral("/cache/gamelist.cache"));
  QVERIFY(cacheFile.open(QIODevice::ReadOnly));
  QByteArray malformedCache = cacheFile.readAll();
  cacheFile.close();
  QVERIFY(malformedCache.size() > 12);
  // Overwrite the first string length (path) with 0xFFFFFFFF.
  malformedCache[8] = '\xff';
  malformedCache[9] = '\xff';
  malformedCache[10] = '\xff';
  malformedCache[11] = '\xff';
  writeFile(root + QStringLiteral("/cache/gamelist.cache"), malformedCache);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("PCSX2 scan interrupted")));
}

void CoreTests::pcsx2UnifiedFilterShowsGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/pcsx2");
  createPcsx2Fixture(root);
  Pcsx2GameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  UnifiedGameModel games;
  games.addSourceModel(&model);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QCOMPARE(library.rowCount(), 1);
  library.setSourceFilter(QStringLiteral("PCSX2"));
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(library.get(0).value(QStringLiteral("title")).toString(),
           QStringLiteral("Crash Twinsanity"));
  library.setSourceFilter(QStringLiteral("Ryujinx"));
  QCOMPARE(library.rowCount(), 0);
}

void CoreTests::pcsx2LauncherBuildsSafeCommands() {
  // Serial ids are not launchable: PCSX2 boots disc images by path.
  QVERIFY(!GameLauncher::pcsx2Command(QStringLiteral("SLUS-20909"), false, false).isValid());
  QVERIFY(!GameLauncher::pcsx2Command(QStringLiteral("SCUS-97399"), false, false).isValid());
  const LaunchCommand native =
      GameLauncher::pcsx2Command(QStringLiteral("path:/games/Crash.iso"), false, false);
  QCOMPARE(native.program, QStringLiteral("pcsx2-qt"));
  QCOMPARE(native.arguments,
           QStringList({QStringLiteral("-nogui"), QStringLiteral("-fullscreen"),
                        QStringLiteral("/games/Crash.iso")}));
  const LaunchCommand flatpak =
      GameLauncher::pcsx2Command(QStringLiteral("path:/games/Crash.iso"), false, true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments,
           QStringList({QStringLiteral("run"), QStringLiteral("net.pcsx2.PCSX2"),
                        QStringLiteral("--"), QStringLiteral("-nogui"),
                        QStringLiteral("-fullscreen"), QStringLiteral("/games/Crash.iso")}));
  // ELF entries must receive -elf <file>.
  const LaunchCommand elf =
      GameLauncher::pcsx2Command(QStringLiteral("path:/games/homebrew.elf"), true, false);
  QCOMPARE(elf.arguments, QStringList({QStringLiteral("-nogui"), QStringLiteral("-fullscreen"),
                                       QStringLiteral("-elf"),
                                       QStringLiteral("/games/homebrew.elf")}));
  QVERIFY(!GameLauncher::pcsx2Command(QStringLiteral("bad;id"), false, false).isValid());
}

void CoreTests::ryujinxScannerImportsRomsMetadataAndPlaytime() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/ryujinx");
  const QString roms = directory.path() + QStringLiteral("/switch-roms");
  createRyujinxFixture(root, roms);

  const RyujinxScanResult result = RyujinxScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.roots, QStringList({root}));
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().titleId, QStringLiteral("0100ABCD12345678"));
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Custom Title"));
  QVERIFY(result.games.constFirst().coverPath.endsWith(QStringLiteral("box.jpg")));
  QCOMPARE(result.games.constFirst().playtimeSeconds, 3600);
  QVERIFY(result.games.constFirst().lastPlayed > 0);
  QVERIFY(!result.games.constFirst().flatpak);
}

void CoreTests::ryujinxScannerRejectsCorruptedDisplayTitles() {
  QStandardPaths::setTestModeEnabled(true);
  const auto restore = qScopeGuard([] { QStandardPaths::setTestModeEnabled(false); });
  QTemporaryDir temp;
  const QString root = temp.filePath("ryujinx");
  const QString roms = temp.filePath("roms");
  writeFile(root + "/Config.json", QJsonDocument(QJsonObject{{"game_dirs", QJsonArray{roms}}}).toJson());
  writeFile(roms + "/Pokemon Fire Red [0100554023408000][v0].nsp", "fixture");
  const QString metadata = root + "/games/0100554023408000/gui/metadata.json";
  writeFile(metadata, QJsonDocument(QJsonObject{{"title", QString(QChar::ReplacementCharacter)}}).toJson());
  auto result = RyujinxScanner::scan({root});
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.first().title, QString("Pokemon Fire Red"));
  writeFile(metadata, QJsonDocument(QJsonObject{{"title", QString::fromUtf8("ポケットモンスター")}}).toJson());
  result = RyujinxScanner::scan({root});
  QCOMPARE(result.games.first().title, QString::fromUtf8("ポケットモンスター"));
}

void CoreTests::ryujinxScannerReadsNspTitleIdAndLocalCovers() {
  // Keep the scanner away from this machine's real icon cache and keys, so
  // the fixture's local cover files decide the result.
  QStandardPaths::setTestModeEnabled(true);
  const auto restoreCache = qScopeGuard([] { QStandardPaths::setTestModeEnabled(false); });
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/ryujinx");
  const QString roms = directory.path() + QStringLiteral("/switch-roms");
  writeFile(root + QStringLiteral("/Config.json"),
            QStringLiteral("{\"version\":70,\"game_dirs\":[\"%1\"]}").arg(roms).toUtf8());
  writeFile(roms + QStringLiteral("/Mystery.nsp"), pfs0WithTicket("0100FEED00000000"));
  writeFile(root + QStringLiteral("/games/0100FEED00000000/covers/icon.png"), "icon");
  writeFile(root + QStringLiteral("/games/0100FEED00000000/gui/metadata.json"),
            "{\"title\":\"Mystery Castle\"}");
  writeFile(roms + QStringLiteral("/Super Mario Odyssey.xci"), "xci");
  writeFile(root + QStringLiteral("/games/0100000000010000/gui/metadata.json"),
            "{\"title\":\"SUPER MARIO ODYSSEY\"}");
  writeFile(root + QStringLiteral("/games/0100000000010000/covers/box.jpg"), "odyssey");
  writeFile(roms + QStringLiteral("/Metroid Prime Remastered/data/games/MPR.nsp"), "mpr");
  writeFile(root + QStringLiteral("/games/010012101468C000/gui/metadata.json"),
            "{\"title\":\"Metroid Prime Remastered\"}");
  writeFile(root + QStringLiteral("/games/010012101468C000/covers/box.jpg"), "mpr-art");

  const RyujinxScanResult result = RyujinxScanner::scan({root});
  QCOMPARE(result.games.size(), 3);
  const RyujinxGameRecord* mystery = nullptr;
  const RyujinxGameRecord* odyssey = nullptr;
  const RyujinxGameRecord* metroid = nullptr;
  for (const RyujinxGameRecord& game : result.games) {
    if (game.titleId == QStringLiteral("0100FEED00000000")) {
      mystery = &game;
    } else if (game.titleId == QStringLiteral("0100000000010000")) {
      odyssey = &game;
    } else if (game.titleId == QStringLiteral("010012101468C000")) {
      metroid = &game;
    }
  }
  QVERIFY(mystery);
  QVERIFY(odyssey);
  QVERIFY(metroid);
  QCOMPARE(mystery->title, QStringLiteral("Mystery Castle"));
  QVERIFY(mystery->coverPath.endsWith(QStringLiteral("icon.png")));
  QCOMPARE(odyssey->title, QStringLiteral("SUPER MARIO ODYSSEY"));
  QVERIFY(odyssey->coverPath.endsWith(QStringLiteral("box.jpg")));
  QCOMPARE(metroid->title, QStringLiteral("Metroid Prime Remastered"));
  QVERIFY(metroid->coverPath.endsWith(QStringLiteral("box.jpg")));
}

void CoreTests::ryujinxScannerSkipsConfiguredAddOnsAndUpdates() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/ryujinx");
  const QString roms = directory.path() + QStringLiteral("/switch-roms");
  const QString base = roms + QStringLiteral("/Game [0100ABCD12346000].nsp");
  const QString configuredUpdate =
      roms + QStringLiteral("/Game Update [0100ABCD12346000][v65536].nsp");
  const QString configuredDlc = roms + QStringLiteral("/Game DLC [0100ABCD12347001].nsp");
  const QString titleIdUpdate = roms + QStringLiteral("/Game Patch [0100ABCD12346800].nsp");
  const QString combinedCartridge = roms + QStringLiteral("/Game Bundle [0100ABCD12347800].xci");
  const QString unclassifiedPackage =
      roms + QStringLiteral("/Bonus Pack [0100ABCD12347002].nsp");
  const QString addOnDir = directory.path() + QStringLiteral("/DLCs-Updates");
  const QString namedDlc =
      addOnDir + QStringLiteral("/Pokemon Legends Z-A [DLC Mega Dimensions].nsp");
  const QString versionedCopy =
      addOnDir + QStringLiteral("/Pokemon Brilliant Diamond v1.3.0.nsp");
  writeFile(root + QStringLiteral("/Config.json"),
            QStringLiteral("{\"version\":70,\"game_dirs\":[\"%1\",\"%2\"]}")
                .arg(roms, addOnDir)
                .toUtf8());
  writeFile(base, "base");
  writeFile(configuredUpdate, "update");
  writeFile(configuredDlc, "dlc");
  writeFile(titleIdUpdate, "update");
  writeFile(combinedCartridge, "combined");
  writeFile(unclassifiedPackage, "ambiguous");
  writeFile(namedDlc, "dlc-file");
  writeFile(versionedCopy, "version-file");
  writeFile(root + QStringLiteral("/games/0100ABCD12346000/updates.json"),
            QStringLiteral("{\"paths\":[\"%1\"],\"selected\":\"%1\"}")
                .arg(configuredUpdate)
                .toUtf8());
  writeFile(root + QStringLiteral("/games/0100ABCD12346000/dlc.json"),
            QStringLiteral("[{\"path\":\"%1\"}]").arg(configuredDlc).toUtf8());
  writeFile(root + QStringLiteral("/games/0100ABCD12346000/gui/metadata.json"),
            "{\"timespan_played\":\"1.06:00:00.5000000\"}");
  writeFile(root + QStringLiteral("/games/0100ABCD12347002/gui/metadata.json"),
            "{\"time_played\":42}");

  const RyujinxScanResult result = RyujinxScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 3);
  QStringList paths;
  for (const RyujinxGameRecord& game : result.games) {
    paths.append(game.path);
  }
  QVERIFY(paths.contains(base));
  QVERIFY(paths.contains(combinedCartridge));
  QVERIFY(paths.contains(unclassifiedPackage));
  QVERIFY(!paths.contains(configuredUpdate));
  QVERIFY(!paths.contains(configuredDlc));
  QVERIFY(!paths.contains(titleIdUpdate));
  QVERIFY(!paths.contains(namedDlc));
  QVERIFY(!paths.contains(versionedCopy));
  for (const RyujinxGameRecord& game : result.games) {
    if (game.path == base) {
      QCOMPARE(game.playtimeSeconds, qint64(108000));
    } else if (game.path == unclassifiedPackage) {
      QCOMPARE(game.playtimeSeconds, qint64(42));
    }
  }
}

void CoreTests::ryujinxModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root =
      directory.path() + QStringLiteral("/.var/app/org.ryujinx.Ryujinx/config/Ryujinx");
  const QString roms = directory.path() + QStringLiteral("/switch-roms");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createRyujinxFixture(root, roms);

  RyujinxGameModel model(database);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.detectedPaths(), QStringList({root}));
  QVERIFY(model.lastScan() > 0);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("Ryujinx"));
  QCOMPARE(model.data(model.index(0), GameRoles::Runner).toString(),
           QStringLiteral("org.ryujinx.Ryujinx"));
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
  RyujinxGameModel reloaded(database);
  QCOMPARE(reloaded.rowCount(), 1);
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
  QCOMPARE(reloaded.data(reloaded.index(0), GameRoles::Runner).toString(),
           QStringLiteral("org.ryujinx.Ryujinx"));
}

void CoreTests::malformedRyujinxDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/ryujinx");
  const QString roms = directory.path() + QStringLiteral("/switch-roms");
  createRyujinxFixture(root, roms);
  RyujinxGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QVERIFY2(model.rowCount() == 1,
           qPrintable(model.statusText() + QStringLiteral(": ") + model.errorText()));
  writeFile(root + QStringLiteral("/Config.json"), "not json");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Ryujinx scan interrupted")));

  // A configured directory that disappeared must keep the cached library.
  writeFile(root + QStringLiteral("/Config.json"),
            QStringLiteral("{\"version\":70,\"game_dirs\":[\"%1/missing\"]}")
                .arg(roms)
                .toUtf8());
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Ryujinx scan interrupted")));
}

void CoreTests::ryujinxLauncherBuildsSafeCommands() {
  // Title ids are display metadata only: Ryujinx launches ROM file paths.
  QVERIFY(!GameLauncher::ryujinxCommand(QStringLiteral("0100ABCD12345678"),
                                        QStringLiteral("ryujinx-wrapper"))
               .isValid());
  const LaunchCommand wrapper =
      GameLauncher::ryujinxCommand(QStringLiteral("/roms/Zelda.nsp"), QStringLiteral("ryujinx-wrapper"));
  QCOMPARE(wrapper.program, QStringLiteral("ryujinx-wrapper"));
  QCOMPARE(wrapper.arguments, QStringList({QStringLiteral("/roms/Zelda.nsp")}));
  // Native builds may ship the binary under different names.
  const LaunchCommand native =
      GameLauncher::ryujinxCommand(QStringLiteral("/roms/Zelda.nsp"), QStringLiteral("Ryujinx"));
  QCOMPARE(native.program, QStringLiteral("Ryujinx"));
  QCOMPARE(native.arguments, QStringList({QStringLiteral("/roms/Zelda.nsp")}));
  const LaunchCommand flatpak =
      GameLauncher::ryujinxCommand(QStringLiteral("path:/roms/Zelda.nsp"), QString{});
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.at(1), QStringLiteral("io.github.ryubing.Ryujinx"));
  QCOMPARE(flatpak.arguments.constLast(), QStringLiteral("/roms/Zelda.nsp"));
  const LaunchCommand legacyFlatpak = GameLauncher::ryujinxCommand(
      QStringLiteral("path:/roms/Zelda.nsp"), QString{}, QStringLiteral("org.ryujinx.Ryujinx"));
  QCOMPARE(legacyFlatpak.arguments.at(1), QStringLiteral("org.ryujinx.Ryujinx"));
  QVERIFY(!GameLauncher::ryujinxCommand(QStringLiteral("bad;id"), QStringLiteral("Ryujinx")).isValid());
  QVERIFY(!GameLauncher::ryujinxCommand(QStringLiteral("0100abcd12345678"), QStringLiteral("Ryujinx"))
               .isValid());
  // Paths with commas, plus signs, and hashes stay launchable.
  QVERIFY(GameLauncher::ryujinxCommand(
              QStringLiteral("/roms/Zelda, Part 2 + [dlc #3].nsp"), QStringLiteral("Ryujinx"))
              .isValid());
  QVERIFY(GameLauncher::ryujinxCommand(
              QStringLiteral("/roms/Zelda: Tears @ Midnight [0100ABCD12345678].xci"),
              QStringLiteral("Ryujinx"))
              .isValid());
  QVERIFY(!GameLauncher::ryujinxCommand(QStringLiteral("/roms/totally-not-a-rom.txt"),
                                        QStringLiteral("Ryujinx"))
               .isValid());
}

void CoreTests::shadps4ScannerImportsGamesAndArtwork() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/shadps4");
  const QString games = directory.path() + QStringLiteral("/ps4");
  createShadps4Fixture(root, games);

  const Shadps4ScanResult result = Shadps4Scanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.roots, QStringList({root}));
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().titleId, QStringLiteral("CUSA00001"));
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Bloodborne"));
  QVERIFY(result.games.constFirst().path.endsWith(QStringLiteral("/eboot.bin")));
  QVERIFY(result.games.constFirst().coverPath.endsWith(QStringLiteral("icon0.png")));
  QVERIFY(result.games.constFirst().heroPath.endsWith(QStringLiteral("pic0.png")));
}

void CoreTests::shadps4ScannerSkipsPatches() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/shadps4");
  const QString games = directory.path() + QStringLiteral("/ps4");
  createShadps4Fixture(root, games);
  const QString patch = games + QStringLiteral("/CUSA00001_patch");
  writeFile(patch + QStringLiteral("/eboot.bin"), "patch");
  writeFile(patch + QStringLiteral("/sce_sys/param.sfo"),
            paramSfo(QStringLiteral("Bloodborne Update"), QStringLiteral("CUSA00001"),
                     QStringLiteral("gp")));

  const Shadps4ScanResult result = Shadps4Scanner::scan({root});
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Bloodborne"));
}

void CoreTests::shadps4ScannerKeepsMergedPatchDumps() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/shadps4");
  const QString games = directory.path() + QStringLiteral("/ps4");
  writeFile(root + QStringLiteral("/config.toml"),
            QStringLiteral("[GUI]\ninstallDirs = [\"%1\"]\n").arg(games).toUtf8());
  writeFile(games + QStringLiteral("/CUSA00900/eboot.bin"), "elf");
  writeFile(games + QStringLiteral("/CUSA00900/sce_sys/param.sfo"),
            paramSfo(QStringLiteral("Bloodborne"), QStringLiteral("CUSA00900"),
                     QStringLiteral("gp")));
  writeFile(games + QStringLiteral("/CUSA00900/sce_sys/icon0.png"), "icon");

  const Shadps4ScanResult result = Shadps4Scanner::scan({root});
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Bloodborne"));
  QCOMPARE(result.games.constFirst().titleId, QStringLiteral("CUSA00900"));
}

void CoreTests::shadps4ModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/shadps4");
  const QString games = directory.path() + QStringLiteral("/ps4");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createShadps4Fixture(root, games);

  Shadps4GameModel model(database);
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("shadPS4"));
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromRoots({root});
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
}

void CoreTests::malformedShadps4DataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/shadps4");
  const QString games = directory.path() + QStringLiteral("/ps4");
  createShadps4Fixture(root, games);
  Shadps4GameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  writeFile(root + QStringLiteral("/config.toml"),
            QStringLiteral("[GUI]\ninstallDirs = [\"%1/missing\"]\n").arg(games).toUtf8());
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("shadPS4 scan interrupted")));
}

void CoreTests::shadps4LauncherBuildsSafeCommands() {
  const LaunchCommand native = GameLauncher::shadps4Command(
      QStringLiteral("/games/CUSA00001/eboot.bin"), QStringLiteral("shadps4"));
  QCOMPARE(native.program, QStringLiteral("shadps4"));
  QCOMPARE(native.arguments,
           QStringList({QStringLiteral("-f"), QStringLiteral("true"), QStringLiteral("-g"),
                        QStringLiteral("/games/CUSA00001/eboot.bin")}));
  const LaunchCommand flatpak = GameLauncher::shadps4Command(
      QStringLiteral("/games/CUSA00001/eboot.bin"), {}, QStringLiteral("net.shadps4.shadPS4"));
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.at(1), QStringLiteral("net.shadps4.shadPS4"));
  QCOMPARE(flatpak.arguments.constLast(), QStringLiteral("/games/CUSA00001/eboot.bin"));
  QVERIFY(!GameLauncher::shadps4Command(QStringLiteral("bad;id"), QStringLiteral("shadps4"))
               .isValid());
  QVERIFY(!GameLauncher::shadps4Command(QStringLiteral("/games/notes.txt"),
                                        QStringLiteral("shadps4"))
               .isValid());
}

void CoreTests::cemuScannerImportsTitlesAndPackages() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/cemu");
  const QString games = directory.path() + QStringLiteral("/wiiu");
  createCemuFixture(root, games);
  writeFile(games + QStringLiteral("/Wind Waker (USA).wua"), "wua");
  writeFile(games + QStringLiteral("/Wind Waker (USA).png"), "cover");

  const CemuScanResult result = CemuScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 2);
  const CemuGameRecord* mario = nullptr;
  const CemuGameRecord* windWaker = nullptr;
  for (const CemuGameRecord& game : result.games) {
    if (game.titleId == QStringLiteral("0005000010101D00")) {
      mario = &game;
    } else if (game.path.endsWith(QStringLiteral(".wua"))) {
      windWaker = &game;
    }
  }
  QVERIFY(mario);
  QVERIFY(windWaker);
  QCOMPARE(mario->title, QStringLiteral("Super Mario 3D World"));
  QVERIFY(mario->coverPath.endsWith(QStringLiteral("iconTex.png")));
  QCOMPARE(windWaker->title, QStringLiteral("Wind Waker"));
  QVERIFY(windWaker->coverPath.endsWith(QStringLiteral(".png")));
}

void CoreTests::cemuScannerUsesTitleListCacheForPackages() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/cemu");
  const QString games = directory.path() + QStringLiteral("/wiiu");
  createCemuFixture(root, games);
  const QString package = games + QStringLiteral("/Breath of the Wild (USA) (DLC) (v208).wua");
  writeFile(package, "wua");
  writeFile(root + QStringLiteral("/mlc01/usr/save/00050000/101c9400/meta/iconTex.png"), "icon");
  writeFile(root + QStringLiteral("/title_list_cache.xml"),
            QStringLiteral("<?xml version=\"1.0\"?>\n<title_list>\n"
                           "<title titleId=\"0005000e101c9400\"><name>Update</name>"
                           "<path>%1</path></title>\n"
                           "<title titleId=\"00050000101c9400\"><name>Breath of the Wild</name>"
                           "<path>%1</path></title>\n"
                           "</title_list>\n")
                .arg(package)
                .toUtf8());

  const CemuScanResult result = CemuScanner::scan({root});
  const CemuGameRecord* botw = nullptr;
  for (const CemuGameRecord& game : result.games) {
    if (game.titleId == QStringLiteral("00050000101C9400")) {
      botw = &game;
    }
  }
  QVERIFY(botw);
  QCOMPARE(botw->gameId, QStringLiteral("00050000101C9400"));
  QCOMPARE(botw->title, QStringLiteral("Breath of the Wild"));
  QVERIFY(botw->coverPath.endsWith(QStringLiteral("iconTex.png")));
}

void CoreTests::cemuScannerSkipsUpdatesAndDlc() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/cemu");
  const QString games = directory.path() + QStringLiteral("/wiiu");
  createCemuFixture(root, games);
  const QString update = games + QStringLiteral("/MarioUpdate");
  writeFile(update + QStringLiteral("/code/app.xml"),
            "<title_id>0005000E10101D00</title_id>");
  writeFile(update + QStringLiteral("/code/game.rpx"), "rpx");
  writeFile(update + QStringLiteral("/meta/meta.xml"),
            "<menu><title_id>0005000E10101D00</title_id>"
            "<longname_en>Mario Update</longname_en></menu>");

  const CemuScanResult result = CemuScanner::scan({root});
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Super Mario 3D World"));
}

void CoreTests::cemuModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/cemu");
  const QString games = directory.path() + QStringLiteral("/wiiu");
  createCemuFixture(root, games);
  CemuGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("Cemu"));
  model.toggleFavorite(0);
  model.refreshFromRoots({root});
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
}

void CoreTests::malformedCemuDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/cemu");
  const QString games = directory.path() + QStringLiteral("/wiiu");
  createCemuFixture(root, games);
  CemuGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  writeFile(root + QStringLiteral("/settings.xml"), "<content><GamePaths>");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Cemu scan interrupted")));
  writeFile(root + QStringLiteral("/settings.xml"),
            QStringLiteral("<content><GamePaths><string>%1/missing</string></GamePaths></content>")
                .arg(games)
                .toUtf8());
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Cemu scan interrupted")));
  writeFile(root + QStringLiteral("/settings.xml"), "<content><GamePaths/></content>");
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 0);
}

void CoreTests::launchFeedbackGuardsRepeatedRequests() {
  QQmlEngine engine;
  QQmlComponent component(&engine, QUrl::fromLocalFile(
      QStringLiteral(OMAKADE_FIXTURE_DIR "/../../qml/components/LaunchFeedback.qml")));
  QScopedPointer<QObject> feedback(component.create());
  QVERIFY2(feedback, qPrintable(component.errorString()));
  QSignalSpy dispatch(feedback.data(), SIGNAL(dispatchRequested(QVariant)));
  QVERIFY(dispatch.isValid());
  auto state = engine.newQObject(feedback.data());
  auto cooldown = state.property("cooldown");
  QCOMPARE(cooldown.property("interval").toInt(), 2000);
  constexpr int cooldownMs = 150;
  cooldown.setProperty("interval", cooldownMs);
  auto request = engine.evaluate("({title:'First game', installation:{appId:'first'}})");
  auto begin = state.property("begin");
  auto finish = state.property("finish");
  QVERIFY(begin.callWithInstance(state, {request}).toBool());
  QVERIFY(state.property("pending").toBool());
  QCOMPARE(state.property("message").toString(), QStringLiteral("Opening First game..."));
  request.property("installation").setProperty("appId", QStringLiteral("second"));
  QVERIFY(!begin.callWithInstance(state, {request}).toBool());
  QCOMPARE(state.property("request").property("installation").property("appId").toString(),
           QStringLiteral("first"));
  QTRY_COMPARE(dispatch.count(), 1);
  finish.callWithInstance(state, {false, QStringLiteral("Missing executable")});
  QVERIFY(!state.property("pending").toBool());
  QVERIFY(state.property("failed").toBool());
  QCOMPARE(state.property("message").toString(), QStringLiteral("Missing executable"));
  QVERIFY(begin.callWithInstance(state, {request}).toBool());
  QVERIFY(!state.property("failed").toBool());
  QTRY_COMPARE(dispatch.count(), 2);
  finish.callWithInstance(state, {true, QStringLiteral("Opening First game")});
  QVERIFY(!begin.callWithInstance(state, {request}).toBool());
  QTRY_VERIFY_WITH_TIMEOUT(!state.property("pending").toBool(), 2500);
  QVERIFY(state.property("message").toString().isEmpty());
  QCOMPARE(dispatch.count(), 2);
  QCOMPARE(state.property("busyText").toString(), QStringLiteral("OPENING..."));

  // A launch that went out can stay busy until its game opens, past the cooldown.
  QVERIFY(begin.callWithInstance(state, {request}).toBool());
  QTRY_COMPARE(dispatch.count(), 3);
  finish.callWithInstance(state, {true, QStringLiteral("Opening First game")});
  state.property("wait").callWithInstance(state, {QStringLiteral("Starting First game.")});
  QVERIFY(state.property("waiting").toBool());
  QCOMPARE(state.property("message").toString(), QStringLiteral("Starting First game."));
  QVERIFY(state.property("busyText").toString().startsWith(QStringLiteral("STARTING")));
  QTest::qWait(cooldownMs * 3 / 2);
  QVERIFY(state.property("pending").toBool());
  QVERIFY(!begin.callWithInstance(state, {request}).toBool());
  feedback->setProperty("reducedMotion", true);
  QCOMPARE(state.property("busyText").toString(), QStringLiteral("STARTING..."));
  state.property("done").callWithInstance(state);
  QVERIFY(!state.property("pending").toBool());
  QVERIFY(!state.property("waiting").toBool());
  QVERIFY(state.property("message").toString().isEmpty());
}

void CoreTests::xeniaScannerImportsRecentTitlesAndDumps() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Xenia");
  const QString dump =
      directory.path() + QStringLiteral("/Xenia/content/Fable II/default.xex");
  QDir().mkpath(directory.path() + QStringLiteral("/Xenia/content/Fable II"));
  writeFile(dump, "xex");
  writeFile(directory.path() + QStringLiteral("/Xenia/content/Fable II/default.png"), "cover");
  writeFile(root + QStringLiteral("/xenia-canary.config.toml"), "storage_root = \"\"\n");
  writeFile(root + QStringLiteral("/recent.toml"),
            QStringLiteral("[0]\nlast_run_time = 1788911947\n"
                           "path = '%1'\n"
                           "title_name = 'Fable II'\n")
                .arg(dump)
                .toUtf8());
  const QString iso = directory.path() + QStringLiteral("/Xenia/Halo Reach.iso");
  writeFile(iso, "iso");

  const XeniaScanResult result = XeniaScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 2);
  bool sawRecent = false;
  bool sawIso = false;
  for (const XeniaGameRecord& game : result.games) {
    if (game.path == dump) {
      sawRecent = true;
      QCOMPARE(game.title, QStringLiteral("Fable II"));
      QVERIFY(game.coverPath.endsWith(QStringLiteral("default.png")));
    } else if (game.path == iso) {
      sawIso = true;
      QCOMPARE(game.title, QStringLiteral("Halo Reach"));
    }
  }
  QVERIFY(sawRecent);
  QVERIFY(sawIso);
}

void CoreTests::xeniaScannerNormalizesWinePaths() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Xenia");
  writeFile(root + QStringLiteral("/xenia-canary.config.toml"), "storage_root = \"\"\n");
  const QString xex = directory.path() + QStringLiteral("/Games/Game/default.xex");
  writeFile(xex, "xex");
  // recent.toml as written by Xenia under Proton: Z:\home\<user>\... backslash paths.
  const QString winePath = QStringLiteral("Z:\\")
                               + xex.mid(1).replace(QLatin1Char('/'), QLatin1Char('\\'));
  writeFile(root + QStringLiteral("/recent.toml"),
            QStringLiteral("[0]\nlast_run_time = 1\npath = '%1'\ntitle_name = 'A Game'\n")
                .arg(winePath)
                .toUtf8());

  const XeniaScanResult result = XeniaScanner::scan({root});
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.first().path, xex);
  QCOMPARE(result.games.first().title, QStringLiteral("A Game"));
}

void CoreTests::xeniaScannerReadsBothTomlStringForms() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Xenia");
  const QString game = directory.path() + QStringLiteral("/Games/Quoted/default.xex");
  writeFile(game, "xex");
  // The writer emits basic (") strings and does not guarantee key order.
  writeFile(root + QStringLiteral("/recent.toml"),
            QStringLiteral("[0]\ntitle_name = \"Quoted Title\"\nlast_run_time = 1\npath = \"%1\"\n")
                .arg(game)
                .toUtf8());

  const XeniaScanResult result = XeniaScanner::scan({root});
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.first().title, QStringLiteral("Quoted Title"));
  QCOMPARE(result.games.first().path, game);
}

void CoreTests::xeniaScannerMarksUnavailableRecentGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Xenia");
  writeFile(root + QStringLiteral("/recent.toml"),
            QStringLiteral("[0]\npath = 'Z:\\Games\\Missing\\default.xex'\ntitle_name = 'Missing'\n")
                .toUtf8());

  const XeniaScanResult result = XeniaScanner::scan({root});
  QVERIFY(result.incomplete);
  QCOMPARE(result.games.size(), 0);

  // A prefix-relative drive letter cannot be resolved without the Wine prefix,
  // so it is skipped rather than imported as a host path.
  QTemporaryDir other;
  QVERIFY(other.isValid());
  const QString otherRoot = other.path() + QStringLiteral("/Xenia");
  writeFile(otherRoot + QStringLiteral("/recent.toml"),
            QStringLiteral("[0]\npath = 'C:\\Games\\Game\\default.xex'\ntitle_name = 'Drive C'\n")
                .toUtf8());
  const XeniaScanResult skipped = XeniaScanner::scan({otherRoot});
  QCOMPARE(skipped.games.size(), 0);
  QVERIFY(!skipped.warnings.isEmpty());
}

void CoreTests::xeniaModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Xenia");
  writeFile(root + QStringLiteral("/xenia-canary.config.toml"), "storage_root = \"\"\n");
  const QString dump =
      directory.path() + QStringLiteral("/Xenia/content/Game X/default.xex");
  QDir().mkpath(directory.path() + QStringLiteral("/Xenia/content/Game X"));
  writeFile(dump, "xex");
  XeniaGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromRoots({root});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("Xenia"));
  QCOMPARE(model.data(model.index(0), GameRoles::System).toString(), QStringLiteral("xbox360"));
  model.toggleFavorite(0);
  model.refreshFromRoots({root});
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
}

void CoreTests::xeniaLauncherBuildsSafeCommands() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString executable = directory.path() + QStringLiteral("/xenia_canary");
  writeFile(executable, "#!/bin/sh\n");
  QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner |
                                                QFile::ReadGroup | QFile::ExeGroup |
                                                QFile::ReadOther | QFile::ExeOther));
  const auto restorePath = redirectPath(directory.path());

  const LaunchCommand command =
      GameLauncher::xeniaCommand(QStringLiteral("/games/Fable II/default.xex"));
  QVERIFY(command.isValid());
  QCOMPARE(QFileInfo(command.program).fileName(), QStringLiteral("xenia_canary"));
  QCOMPARE(command.arguments, QStringList({QStringLiteral("/games/Fable II/default.xex")}));
  QVERIFY(!GameLauncher::xeniaCommand(QStringLiteral("bad;id")).isValid());
  QVERIFY(!GameLauncher::xeniaCommand(QStringLiteral("/games/notes.txt")).isValid());
  QVERIFY(!GameLauncher::xeniaCommand(QStringLiteral("/games")).isValid());
  // Disc images and archives the scanner imports are launchable targets too.
  QVERIFY(GameLauncher::xeniaCommand(QStringLiteral("/games/halo.iso")).isValid());
  QVERIFY(GameLauncher::xeniaCommand(QStringLiteral("/games/arcade.zar")).isValid());
}

void CoreTests::xeniaLauncherRejectsMissingEmulator() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const auto restorePath = redirectPath(directory.path());
  const LaunchCommand command =
      GameLauncher::xeniaCommand(QStringLiteral("/games/Fable II/default.xex"));
  QVERIFY(!command.isValid());
}

namespace {
// A Switch 2 package as Lichii loads it: "NUP\1", the offset of its "TOC\1" block, and
// the application id at the start of that block's first entry.
QByteArray lichiiPackage(quint64 titleId) {
  QByteArray package(0x100, '\0');
  package.replace(0, 4, QByteArrayLiteral("NUP\x01"));
  qToLittleEndian<quint64>(0x80, package.data() + 8);
  package.replace(0x80, 4, QByteArrayLiteral("TOC\x01"));
  qToLittleEndian<quint64>(titleId, package.data() + 0xB0);
  return package;
}

struct LichiiFixture {
  LichiiInstall install;
  // Written the way Lichii writes it, through QSettings, after the three console storage
  // entries every Lichii config starts with.
  void write(const QVector<QPair<QString, bool>>& folders, const QStringList& recent = {}) const {
    QVERIFY(QDir().mkpath(install.configPath));
    QSettings settings(install.configPath + QStringLiteral("/qt-config.ini"), QSettings::IniFormat);
    settings.clear();
    settings.beginGroup(QStringLiteral("UI"));
    settings.beginWriteArray(QStringLiteral("Paths/gamedirs"));
    int index = 0;
    for (const QString& storage :
         {QStringLiteral("SDMC"), QStringLiteral("UserNAND"), QStringLiteral("SysNAND")}) {
      settings.setArrayIndex(index++);
      settings.setValue(QStringLiteral("path"), storage);
    }
    for (const auto& folder : folders) {
      settings.setArrayIndex(index++);
      settings.setValue(QStringLiteral("path"), folder.first);
      settings.setValue(QStringLiteral("deep_scan/default"), true);
      settings.setValue(QStringLiteral("deep_scan"), folder.second);
    }
    settings.endArray();
    if (!recent.isEmpty()) {
      settings.setValue(QStringLiteral("Paths/recentFiles"), recent.join(QStringLiteral(", ")));
    }
    settings.sync();
    QCOMPARE(settings.status(), QSettings::NoError);
  }
};

LichiiFixture lichiiFixture(const QString& root) {
  return {{.configPath = root + QStringLiteral("/config/lichii"),
           .dataPath = root + QStringLiteral("/data/lichii"),
           .cachePath = root + QStringLiteral("/cache/lichii")}};
}

const LichiiGameRecord* lichiiGame(const LichiiScanResult& result, const QString& path) {
  for (const LichiiGameRecord& game : result.games) {
    if (game.path == path) {
      return &game;
    }
  }
  return nullptr;
}
} // namespace

void CoreTests::lichiiScannerReadsGameFoldersRecentFilesAndPlaytime() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const LichiiFixture fixture = lichiiFixture(directory.path());
  const QString dumps = directory.path() + QStringLiteral("/roms/switch");
  const QString party = dumps + QStringLiteral("/Party Fixture [01006FE013472000][v0](eShop).nsp");
  writeFile(party, "nsp");
  writeFile(dumps + QStringLiteral("/Party Fixture.png"), "not the cover: the stem differs");
  writeFile(dumps + QStringLiteral("/Party Fixture [01006FE013472000][v0](eShop).png"), "cover");
  // Updates and add-on content are not games of their own, by id or by name.
  writeFile(dumps + QStringLiteral("/Party Fixture [01006FE013472800][v65536].nsp"), "nsp");
  writeFile(dumps + QStringLiteral("/Party Fixture [DLC].nsp"), "nsp");
  writeFile(dumps + QStringLiteral("/notes.txt"), "text");
  // The folder is not marked for a deep scan, so Lichii does not look below it.
  writeFile(dumps + QStringLiteral("/more/Nested Fixture.xci"), "xci");
  // A portable bundle: one game beside the emulator's own "user" folder.
  const QString bundle = directory.path() + QStringLiteral("/Kart Fixture");
  const QString kart = bundle + QStringLiteral("/games/KF.nup");
  writeFile(kart, lichiiPackage(0x0400C3F00006E000ULL));
  QVERIFY(QDir().mkpath(bundle + QStringLiteral("/user")));
  // Opened once with Load File, from a folder Lichii does not list.
  const QString homebrew = directory.path() + QStringLiteral("/loose/Homebrew_Fixture v1.2.0.nro");
  writeFile(homebrew, "nro");
  fixture.write({{dumps, false}, {bundle + QStringLiteral("/games"), false}},
                {kart, homebrew, directory.path() + QStringLiteral("/deleted/Gone.nsp")});

  QByteArray playtime(32, '\0');
  qToLittleEndian<quint64>(0x0400C3F00006E000ULL, playtime.data());
  qToLittleEndian<quint64>(1791, playtime.data() + 8);
  qToLittleEndian<quint64>(0x01006FE013472000ULL, playtime.data() + 16);
  qToLittleEndian<quint64>(60, playtime.data() + 24);
  writeFile(fixture.install.dataPath + QStringLiteral("/play_time/playtime.bin"), playtime);
  writeFile(fixture.install.cachePath + QStringLiteral("/launched.json"),
            R"({"0400C3F00006E000": {"launch_count": 5, "timestamp": 1794658519},
                "01006FE013472000": 1794600000, "0100AAAA00000000": 1e300})");

  const LichiiScanResult result = LichiiScanner::scan({fixture.install});
  QVERIFY2(!result.incomplete, qPrintable(result.warnings.join(QLatin1Char('\n'))));
  QCOMPARE(result.roots, QStringList({fixture.install.configPath}));
  QCOMPARE(result.games.size(), 3);

  const LichiiGameRecord* switchGame = lichiiGame(result, party);
  QVERIFY(switchGame != nullptr);
  QCOMPARE(switchGame->title, QStringLiteral("Party Fixture"));
  QCOMPARE(switchGame->titleId, QStringLiteral("01006FE013472000"));
  QCOMPARE(switchGame->gameId, QStringLiteral("path:") + party);
  QVERIFY(switchGame->coverPath.endsWith(QStringLiteral("(eShop).png")));
  QCOMPARE(switchGame->playtimeSeconds, qint64(60));
  // Older Lichii builds wrote the bare timestamp.
  QCOMPARE(switchGame->lastPlayed, qint64(1794600000));
  QVERIFY(!LichiiScanner::isSwitch2(*switchGame));

  const LichiiGameRecord* switch2Game = lichiiGame(result, kart);
  QVERIFY(switch2Game != nullptr);
  QCOMPARE(switch2Game->title, QStringLiteral("Kart Fixture"));
  QCOMPARE(switch2Game->titleId, QStringLiteral("0400C3F00006E000"));
  QCOMPARE(switch2Game->playtimeSeconds, qint64(1791));
  QCOMPARE(switch2Game->lastPlayed, qint64(1794658519));
  QVERIFY(LichiiScanner::isSwitch2(*switch2Game));

  const LichiiGameRecord* recentGame = lichiiGame(result, homebrew);
  QVERIFY(recentGame != nullptr);
  QCOMPARE(recentGame->title, QStringLiteral("Homebrew Fixture"));
  QVERIFY(recentGame->titleId.isEmpty());

  // Discovery is read-only: reading the settings leaves nothing behind in Lichii's folder.
  QCOMPARE(QDir(fixture.install.configPath).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
           QStringList({QStringLiteral("qt-config.ini")}));
  // A setup Lichii never wrote a config for is not a Lichii setup.
  const LichiiScanResult absent =
      LichiiScanner::scan({lichiiFixture(directory.path() + QStringLiteral("/none")).install});
  QVERIFY(absent.roots.isEmpty());
  QVERIFY(!absent.incomplete);
}

void CoreTests::lichiiScannerFollowsDeepScanAndReportsMissingFolders() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const LichiiFixture fixture = lichiiFixture(directory.path());
  const QString dumps = directory.path() + QStringLiteral("/dumps");
  const QString nested = dumps + QStringLiteral("/shelf/Nested Fixture.xci");
  writeFile(nested, "xci");
  writeFile(dumps + QStringLiteral("/Top Fixture.nsz"), "nsz");
  fixture.write({{dumps, true}});
  const LichiiScanResult deep = LichiiScanner::scan({fixture.install});
  QVERIFY(!deep.incomplete);
  QCOMPARE(deep.games.size(), 2);
  QVERIFY(lichiiGame(deep, nested) != nullptr);
  QCOMPARE(lichiiGame(deep, nested)->title, QStringLiteral("Nested Fixture"));

  // A folder that is gone is usually a drive that is not mounted: the scan says so
  // instead of reporting an empty library, and the model keeps what it had.
  LichiiGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromInstalls({fixture.install});
  QCOMPARE(model.rowCount(), 2);
  fixture.write({{dumps, true}, {directory.path() + QStringLiteral("/unmounted"), false}});
  const LichiiScanResult partial = LichiiScanner::scan({fixture.install});
  QVERIFY(partial.incomplete);
  QVERIFY(partial.warnings.join(QLatin1Char('\n')).contains(QStringLiteral("/unmounted")));
  // Games in the folders that can be read still arrive while another one is missing.
  writeFile(dumps + QStringLiteral("/New Fixture.nsp"), "nsp");
  model.refreshFromInstalls({fixture.install});
  QCOMPARE(model.rowCount(), 3);
  QVERIFY(model.lichiiDetected());
  QVERIFY(model.errorText().contains(QStringLiteral("/unmounted")));

  // A nested folder that cannot be listed hides nothing it held before.
  const QString shelf = dumps + QStringLiteral("/shelf");
  QVERIFY(QFile::setPermissions(shelf, QFileDevice::ExeOwner));
  if (!QDir(shelf).isReadable()) {
    fixture.write({{dumps, true}});
    const LichiiScanResult locked = LichiiScanner::scan({fixture.install});
    QVERIFY(locked.incomplete);
    model.refreshFromInstalls({fixture.install});
    QCOMPARE(model.rowCount(), 3);
  }
  QVERIFY(QFile::setPermissions(shelf, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                           QFileDevice::ExeOwner));

  // Settings that cannot be read as settings are reported, never treated as "no games".
  QVERIFY(QDir().mkpath(directory.path() + QStringLiteral("/broken/config/lichii/qt-config.ini")));
  const LichiiScanResult unreadable =
      LichiiScanner::scan({lichiiFixture(directory.path() + QStringLiteral("/broken")).install});
  QVERIFY(unreadable.roots.isEmpty());
}

void CoreTests::lichiiScannerNamesFilesThatOnlyCarryATitleId() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const LichiiFixture fixture = lichiiFixture(directory.path());
  // In a bundle the folder names the game.
  const QString bundle = directory.path() + QStringLiteral("/Legend of Fixture, The - Ocarina");
  const QString bundled = bundle + QStringLiteral("/games/0400486024dec000_v131072.nup");
  writeFile(bundled, lichiiPackage(0x0400486024DEC000ULL));
  QVERIFY(QDir().mkpath(bundle + QStringLiteral("/user")));
  // In a folder made for the game, that folder does.
  const QString foldered =
      directory.path() + QStringLiteral("/library/Odyssey Fixture/0400AAAA0000C000.nup");
  writeFile(foldered, lichiiPackage(0x0400AAAA0000C000ULL));
  // In a shared folder nothing names it, so the id is shown rather than "roms".
  const QString shared = directory.path() + QStringLiteral("/roms/0400bbbb0000e000_v0.nup");
  writeFile(shared, "not a package");
  // A package whose contents block is not where its header says keeps the id unknown.
  const QString damaged = directory.path() + QStringLiteral("/roms/Damaged Fixture.nup");
  QByteArray wrong = lichiiPackage(0x0400CCCC0000E000ULL);
  wrong.replace(0x80, 4, QByteArrayLiteral("XXXX"));
  writeFile(damaged, wrong);
  // An update packaged on its own is not a game.
  writeFile(directory.path() + QStringLiteral("/roms/Odd Fixture.nup"),
            lichiiPackage(0x0400DDDD0000E800ULL));
  fixture.write({{bundle + QStringLiteral("/games"), false},
                 {directory.path() + QStringLiteral("/library"), true},
                 {directory.path() + QStringLiteral("/roms"), false}});

  const LichiiScanResult result = LichiiScanner::scan({fixture.install});
  QVERIFY(!result.incomplete);
  QVERIFY(lichiiGame(result, bundled) != nullptr);
  QCOMPARE(lichiiGame(result, bundled)->title, QStringLiteral("The Legend of Fixture - Ocarina"));
  QCOMPARE(lichiiGame(result, bundled)->titleId, QStringLiteral("0400486024DEC000"));
  QVERIFY(lichiiGame(result, foldered) != nullptr);
  QCOMPARE(lichiiGame(result, foldered)->title, QStringLiteral("Odyssey Fixture"));
  QVERIFY(lichiiGame(result, shared) != nullptr);
  QCOMPARE(lichiiGame(result, shared)->title, QStringLiteral("0400BBBB0000E000"));
  QVERIFY(lichiiGame(result, damaged) != nullptr);
  QCOMPARE(lichiiGame(result, damaged)->title, QStringLiteral("Damaged Fixture"));
  QVERIFY(lichiiGame(result, damaged)->titleId.isEmpty());
  QVERIFY(LichiiScanner::isSwitch2(*lichiiGame(result, damaged)));
  QCOMPARE(result.games.size(), 4);
}

void CoreTests::lichiiModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const LichiiFixture fixture = lichiiFixture(directory.path());
  const QString bundle = directory.path() + QStringLiteral("/Kart Fixture");
  const QString kart = bundle + QStringLiteral("/games/KF.nup");
  writeFile(kart, lichiiPackage(0x0400C3F00006E000ULL));
  QVERIFY(QDir().mkpath(bundle + QStringLiteral("/user")));
  const QString party = directory.path() + QStringLiteral("/roms/Party Fixture.nsp");
  writeFile(party, "nsp");
  fixture.write({{bundle + QStringLiteral("/games"), false},
                 {directory.path() + QStringLiteral("/roms"), false}});
  QByteArray playtime(16, '\0');
  qToLittleEndian<quint64>(0x0400C3F00006E000ULL, playtime.data());
  qToLittleEndian<quint64>(7200, playtime.data() + 8);
  writeFile(fixture.install.dataPath + QStringLiteral("/play_time/playtime.bin"), playtime);

  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  {
    LichiiGameModel model(database);
    model.refreshFromInstalls({fixture.install});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.data(model.index(0), GameRoles::Title).toString(), QStringLiteral("Kart Fixture"));
    QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("Lichii"));
    QCOMPARE(model.data(model.index(0), GameRoles::System).toString(), QStringLiteral("switch"));
    QCOMPARE(model.data(model.index(0), GameRoles::InstallPath).toString(), kart);
    QCOMPARE(model.data(model.index(0), GameRoles::LaunchTarget).toString(), kart);
    QCOMPARE(model.data(model.index(0), GameRoles::PlaytimeSeconds).toLongLong(), qint64(7200));
    QCOMPARE(model.data(model.index(0), GameRoles::Hours).toInt(), 2);
    QVERIFY(model.data(model.index(0), GameRoles::Description).toString().contains(
        QStringLiteral("Switch 2")));
    QVERIFY(!model.data(model.index(1), GameRoles::Description).toString().contains(
        QStringLiteral("Switch 2")));
    model.toggleFavorite(0);
    model.toggleHidden(1);
    model.refreshFromInstalls({fixture.install});
    QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
    QVERIFY(model.data(model.index(1), GameRoles::Hidden).toBool());
  }
  // The cache carries the library, the folders and the personal state into the next start.
  LichiiGameModel reopened(database);
  QCOMPARE(reopened.rowCount(), 2);
  QVERIFY(reopened.lichiiDetected());
  QCOMPARE(reopened.detectedPaths(), QStringList({fixture.install.configPath}));
  QVERIFY(reopened.data(reopened.index(0), GameRoles::Favorite).toBool());
  // A game removed from Lichii's folders leaves the library on the next complete scan.
  QVERIFY(QFile::remove(party));
  reopened.refreshFromInstalls({fixture.install});
  QCOMPARE(reopened.rowCount(), 1);
}

void CoreTests::lichiiLauncherBuildsSafeCommands() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString executable = directory.path() + QStringLiteral("/lichii");
  writeFile(executable, "#!/bin/sh\n");
  QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner |
                                                QFile::ReadGroup | QFile::ExeGroup |
                                                QFile::ReadOther | QFile::ExeOther));
  const auto restorePath = redirectPath(directory.path());

  const LaunchCommand command =
      GameLauncher::lichiiCommand(QStringLiteral("path:/games/Kart World/games/MKW.nup"));
  QVERIFY(command.isValid());
  QCOMPARE(command.program, executable);
  QCOMPARE(command.arguments,
           QStringList({QStringLiteral("-f"), QStringLiteral("-g"),
                        QStringLiteral("/games/Kart World/games/MKW.nup")}));
  for (const QString& extension :
       {QStringLiteral("nup"), QStringLiteral("nsp"), QStringLiteral("xci"), QStringLiteral("nsz"),
        QStringLiteral("xcz"), QStringLiteral("nro"), QStringLiteral("NUP")}) {
    QVERIFY2(GameLauncher::lichiiCommand(QStringLiteral("/games/Game.") + extension).isValid(),
             qPrintable(extension));
  }
  QVERIFY(!GameLauncher::lichiiCommand(QStringLiteral("bad;id")).isValid());
  QVERIFY(!GameLauncher::lichiiCommand(QStringLiteral("/games/notes.txt")).isValid());
  QVERIFY(!GameLauncher::lichiiCommand(QStringLiteral("/games")).isValid());
  QVERIFY(!GameLauncher::lichiiCommand(QString{}).isValid());
  QVERIFY(GameLauncher::watchesEarlyExit(QStringLiteral("Lichii")));
}

void CoreTests::lichiiLauncherFindsTheAppImageThroughItsDesktopEntry() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QVERIFY(QDir().mkpath(directory.path() + QStringLiteral("/bin")));
  const auto restorePath = redirectPath(directory.path() + QStringLiteral("/bin"));
  const auto restoreDataHome =
      redirectVariable("XDG_DATA_HOME", (directory.path() + QStringLiteral("/share")).toUtf8());
  const auto restoreDataDirs =
      redirectVariable("XDG_DATA_DIRS", (directory.path() + QStringLiteral("/system")).toUtf8());
  const auto restoreHome = redirectVariable("HOME", directory.path().toUtf8());
  // Neither on PATH nor registered: not installed.
  QVERIFY(!GameLauncher::lichiiLauncher().isValid());
  QVERIFY(!GameLauncher::lichiiCommand(QStringLiteral("/games/Game.nup")).isValid());

  // The AppImage lives in a folder with a space in it, outside PATH; its desktop entry
  // is the one record of where.
  const QString appImage = directory.path() + QStringLiteral("/My Applications/lichii.AppImage");
  const QString entry =
      directory.path() + QStringLiteral("/share/applications/io.github.zortos293.lichii.desktop");
  writeFile(entry, QStringLiteral("[Desktop Entry]\nType=Application\nName=Lichii\n"
                                  "Exec=\"%1\" %f\n")
                       .arg(appImage)
                       .toUtf8());
  // An entry that outlived its AppImage does not make Lichii installed.
  QVERIFY(!GameLauncher::lichiiLauncher().isValid());
  writeFile(appImage, "#!/bin/sh\n");
  QVERIFY(!GameLauncher::lichiiLauncher().isValid());
  QVERIFY(QFile::setPermissions(appImage, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  QCOMPARE(GameLauncher::lichiiLauncher().program, appImage);
  const LaunchCommand command = GameLauncher::lichiiCommand(QStringLiteral("/games/Game.nup"));
  QCOMPARE(command.program, appImage);
  QCOMPARE(command.arguments, QStringList({QStringLiteral("-f"), QStringLiteral("-g"),
                                           QStringLiteral("/games/Game.nup")}));

  // An Exec line that wraps Lichii, here to set a variable for it, is kept whole: the
  // game arguments go after everything the entry already passes.
  const QString wrapper = directory.path() + QStringLiteral("/bin/env");
  writeFile(wrapper, "#!/bin/sh\n");
  QVERIFY(QFile::setPermissions(wrapper, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  writeFile(entry, QStringLiteral("[Desktop Entry]\nType=Application\nName=Lichii\n"
                                  "Exec=env SDL_JOYSTICK_HIDAPI_STEAM=0 \"%1\" %f\n")
                       .arg(appImage)
                       .toUtf8());
  const LaunchCommand wrapped = GameLauncher::lichiiCommand(QStringLiteral("/games/Game.nup"));
  QCOMPARE(wrapped.program, wrapper);
  QCOMPARE(wrapped.arguments,
           QStringList({QStringLiteral("SDL_JOYSTICK_HIDAPI_STEAM=0"), appImage, QStringLiteral("-f"),
                        QStringLiteral("-g"), QStringLiteral("/games/Game.nup")}));
  QString workingDirectory;
  QVERIFY(GameLauncher::lichiiLauncher(&workingDirectory).isValid());
  QCOMPARE(workingDirectory, directory.path() + QStringLiteral("/bin"));

  // AppImage tools register the entry under a name of their own, with a working folder.
  QVERIFY(QFile::remove(entry));
  const QString gearLever =
      directory.path() + QStringLiteral("/share/applications/gearlever_lichii_a1b2c3.desktop");
  writeFile(gearLever,
            QStringLiteral("[Desktop Entry]\nType=Application\nName=Lichii\nPath=/srv/lichii\n"
                           "Exec=\"%1\" %U\n")
                .arg(appImage)
                .toUtf8());
  workingDirectory.clear();
  QCOMPARE(GameLauncher::lichiiLauncher(&workingDirectory).program, appImage);
  QCOMPARE(workingDirectory, QStringLiteral("/srv/lichii"));

  // A release AppImage left in ~/Applications, with no entry and not on PATH.
  QVERIFY(QFile::remove(gearLever));
  QVERIFY(!GameLauncher::lichiiLauncher().isValid());
  const QString release =
      directory.path() + QStringLiteral("/Applications/lichii-linux-x86_64.AppImage");
  writeFile(release, "#!/bin/sh\n");
  QVERIFY(QFile::setPermissions(release, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  QCOMPARE(GameLauncher::lichiiLauncher().program, release);
}

void CoreTests::lichiiSettingStaysAutomaticUntilChosen() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/config.toml");
  const auto contents = [&path] {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString{};
  };
  {
    AppSettings settings(path);
    QVERIFY(settings.lichiiAutoEnabled());
    QVERIFY(!settings.lichiiEnabled());
    settings.setReducedMotion(true);
  }
  // Saving an unrelated setting must not pin the source off before Lichii is ever found.
  QVERIFY(!contents().contains(QStringLiteral("lichii_enabled")));
  {
    AppSettings settings(path);
    QVERIFY(settings.lichiiAutoEnabled());
    QSignalSpy changed(&settings, &AppSettings::sourcesChanged);
    settings.setLichiiEnabled(false);
    QCOMPARE(changed.size(), 1);
    QVERIFY(!settings.lichiiAutoEnabled());
  }
  QVERIFY(contents().contains(QStringLiteral("lichii_enabled = false")));
  {
    AppSettings settings(path);
    QVERIFY(!settings.lichiiAutoEnabled());
    QVERIFY(!settings.lichiiEnabled());
    settings.setLichiiEnabled(true);
  }
  AppSettings reloaded(path);
  QVERIFY(reloaded.lichiiEnabled());
  QVERIFY(!reloaded.lichiiAutoEnabled());
}
