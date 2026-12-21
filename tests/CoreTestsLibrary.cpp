#include "CoreTests.h"
#include "CoreTestSupport.h"

using namespace CoreTestSupport;

namespace {

// Counts every game read, so a test can tell a single-game event from a walk over the library.
class CountingStatusSource final : public QIdentityProxyModel {
  Q_OBJECT
public:
  mutable int reads = 0;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
    ++reads;
    return QIdentityProxyModel::data(index, role);
  }
signals:
  void statusChanged();
};

} // namespace

void CoreTests::startupBenchmarkDoesNotActivateAnotherInstance() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  QLocalServer otherInstance;
  QVERIFY(otherInstance.listen(temp.filePath(QStringLiteral("omakade-%1").arg(getuid()))));
  QProcess benchmark;
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("TMPDIR", temp.path());
  environment.insert("XDG_RUNTIME_DIR", temp.path());
  environment.insert("XDG_CONFIG_HOME", temp.filePath("config"));
  environment.insert("XDG_DATA_HOME", temp.filePath("data"));
  environment.insert("XDG_CACHE_HOME", temp.filePath("cache"));
  environment.insert("QT_QPA_PLATFORM", "offscreen");
  environment.insert("QT_QUICK_BACKEND", "software");
  environment.insert("QT_FORCE_STDERR_LOGGING", "1");
  environment.insert("HYPRLAND_INSTANCE_SIGNATURE", "");
  environment.insert("DBUS_SESSION_BUS_ADDRESS", "unix:path=" + temp.filePath("no-session-bus"));
  benchmark.setProcessEnvironment(environment);
  benchmark.setProcessChannelMode(QProcess::MergedChannels);
  benchmark.start(QCoreApplication::applicationDirPath() + "/../omakade-uitest",
                  {"--couch", "--stress-test", "--benchmark"});
  QVERIFY(benchmark.waitForFinished(10000));
  const QByteArray output = benchmark.readAll();
  QCOMPARE(benchmark.exitStatus(), QProcess::NormalExit);
  QCOMPARE(benchmark.exitCode(), 0);
  QVERIFY2(output.contains("First frame in"), output.constData());
  QVERIFY(!otherInstance.waitForNewConnection(20));
  QVERIFY(!otherInstance.hasPendingConnections());
  QVERIFY(!QFileInfo::exists(temp.filePath("config/omakade/config.toml")));
}

void CoreTests::sessionRecoveryPreservesLiveProgress() {
  QSqlDatabase db;
  QVERIFY(SessionDatabase::open(db, ":memory:", "live-recovery"));
  ProcessSnapshot self;
  for (const auto& process : ProcFs::listProcesses())
    if (process.pid == QCoreApplication::applicationPid())
      self = process;
  QVERIFY(self.procStart > 0);
  self.comm = "Ryujinx";
  self.arguments = {"Ryujinx", "/games/live.nsp"};
  ProcessProfileSet profiles;
  profiles.emulators.append({.name = "Ryujinx", .binaries = {"Ryujinx"}});
  profiles.romExtensions = {"nsp"};
  const auto id = SessionDatabase::beginSession(db, "/games/live.nsp", "Ryujinx", 1000, self.pid,
                                                self.procStart);
  SessionDatabase::updateProgress(db, id, 120, 1120);
  qint64 ms = 0;
  {
    SessionRecorder recorder(db, [&] { return ms; });
    recorder.setFlushIntervalMs(1);
    recorder.recover({self}, profiles, 9000);
    QCOMPARE(recorder.activeCount(), 1);
    ms = 30000;
    recorder.sync(ProcessMatcher::match({self}, profiles), 9030);
    QCOMPARE(SessionDatabase::trackedSecondsByPath(db).value("/games/live.nsp"), qint64(150));
  }
  {
    SessionRecorder recorder(db, [&] { return ms; });
    recorder.recover({self}, profiles, 9990);
    ms += 10000;
    recorder.endAll(10000);
    QCOMPARE(SessionDatabase::trackedSecondsByPath(db).value("/games/live.nsp"), qint64(160));
    QVERIFY(SessionDatabase::openSessions(db).isEmpty());
  }
  db.close();
  db = {};
  QSqlDatabase::removeDatabase("live-recovery");
}

void CoreTests::sessionBaselineHandlesFirstAndLateObservation() {
  QTemporaryDir temp;
  const auto path = temp.filePath("library.sqlite3");
  QSqlDatabase db;
  QVERIFY(SessionDatabase::open(db, path, "first-baseline"));
  {
    PlaySessionStore store(path);
    store.observeImportedPlaytime("/games/new.nsp", 0);
    auto id = SessionDatabase::beginSession(db, "/games/new.nsp", "Ryujinx", 1000, 1, 1);
    SessionDatabase::endSession(db, id, 1600, 600);
    store.observeImportedPlaytime("/games/new.nsp", 600);
    store.setEnabled(false);
    store.setEnabled(true);
    QCOMPARE(store.displaySeconds("/games/new.nsp", 600), qint64(600));
    // The daemon recorded this game before the UI imported its counter.
    id = SessionDatabase::beginSession(db, "/games/late.nsp", "Ryujinx", 1000, 2, 2);
    SessionDatabase::endSession(db, id, 1600, 600);
    store.observeImportedPlaytime("/games/late.nsp", 4200);
    store.setEnabled(false);
    store.setEnabled(true);
    QCOMPARE(store.displaySeconds("/games/late.nsp", 4200), qint64(4200));
    id = SessionDatabase::beginSession(db, "/games/late.nsp", "Ryujinx", 2000, 2, 2);
    SessionDatabase::endSession(db, id, 2300, 300);
    store.setEnabled(false);
    store.setEnabled(true);
    QCOMPARE(store.displaySeconds("/games/late.nsp", 4200), qint64(4500));
    QVERIFY(PlaySessionStore::provenance(&store, "/games/late.nsp", 4200)
                .contains("Recorded by Omakade: 15m"));
    store.setEnabled(false);
    QCOMPARE(store.displaySeconds("/games/late.nsp", 4200), qint64(4200));
    const auto provenance = PlaySessionStore::provenance(&store, "/games/late.nsp", 4200);
    QVERIFY(provenance.contains("Imported from emulator: 1h 10m"));
    QVERIFY(provenance.contains("Recorded by Omakade: 15m"));
    QVERIFY(provenance.contains("not applied while recording is off"));
  }
  {
    PlaySessionStore reopened(path);
    QCOMPARE(reopened.displaySeconds("/games/new.nsp", 600), qint64(600));
    QCOMPARE(reopened.displaySeconds("/games/late.nsp", 4500), qint64(4500));
  }
  db.close();
  db = {};
  QSqlDatabase::removeDatabase("first-baseline");
}

void CoreTests::metadataRefreshReplacesProviderFieldsAndPersists() {
  QTemporaryDir temp;
  const auto path = temp.filePath("library.sqlite3");
  const QByteArray json = R"([{"id":42,"name":"Example","platforms":[6,130],
    "first_release_date":870048000,"summary":"An adventure.",
    "genres":[{"name":"Adventure"}],"involved_companies":[
    {"company":{"name":"Studio"},"developer":true}]}])";
  const auto match = GameMetadata::parseMatches(json, {130}).first().toMap();
  QCOMPARE(match.value("releaseText").toString(),
           QLocale::system().toString(QDate(1997, 7, 28), QStringLiteral("MMM d, yyyy")));
  {
    GameMetadata metadata(path, nullptr);
    metadata.m_active = {{"metadataKey", "example"}, {"title", "Example"}, {"system", "switch"}};
    metadata.m_manual = true;
    metadata.acceptMatch(match);
    QCOMPARE(metadata.entry("example").value("platformText").toString(),
             ConsoleCatalog::displayNameFor("switch"));
    QVERIFY(metadata.entry("example").value("manualMatch").toBool());
  }
  const QString binaryKey = QStringLiteral("Steam") + QChar::Null + QChar::Null +
                            QStringLiteral("3357650");
  {
    GameMetadata metadata(path, nullptr);
    metadata.persist(binaryKey,
                     {{"summary", "Binary key survives"}, {"igdbId", 134612},
                      {"igdbCoverUrl",
                       "https://images.igdb.com/igdb/image/upload/t_cover_big_2x/cobxnx.jpg"}});
  }
  {
    GameMetadata metadata(path, nullptr);
    QCOMPARE(metadata.entry("example").value("summary").toString(), QString("An adventure."));
    QCOMPARE(metadata.entry(binaryKey).value("summary").toString(),
             QStringLiteral("Binary key survives"));
    metadata.m_active = {{"metadataKey", "example"}, {"title", "Example"}, {"system", "switch"}};
    metadata.m_busy = true;
    metadata.m_igdbStage = "games";
    metadata.matchResult({}, "Offline");
    QCOMPARE(metadata.entry("example").value("summary").toString(), QString("An adventure."));
    const auto sparse =
        GameMetadata::parseMatches(R"([{"id":42,"name":"Example","platforms":[130]}])", {130})
            .first()
            .toMap();
    metadata.acceptMatch(sparse);
    QVERIFY(metadata.entry("example").value("summary").toString().isEmpty());
    QVERIFY(metadata.entry("example").value("genres").toStringList().isEmpty());
    QVERIFY(metadata.entry("example").value("developers").toStringList().isEmpty());
    QVERIFY(metadata.entry("example").value("releaseText").toString().isEmpty());
    QVERIFY(metadata.entry("example").value("manualMatch").toBool());
  }
  GameMetadata reopened(path, nullptr);
  QVERIFY(reopened.entry("example").value("summary").toString().isEmpty());
  QCOMPARE(reopened.entry("example").value("igdbId").toLongLong(), qint64(42));
}

namespace {
// The owner, group and other bits of a path, without Qt's current-user bits.
QFile::Permissions modeOf(const QString& path) {
  return QFileInfo(path).permissions() &
         (QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup |
          QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther |
          QFile::ExeOther);
}
const QFile::Permissions kPrivateFolder = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
const QFile::Permissions kPrivateFile = QFile::ReadOwner | QFile::WriteOwner;

// A permissive umask, as many desktops use, restored when the test ends.
auto permissiveUmask() {
  const mode_t previous = ::umask(022);
  return qScopeGuard([previous] { ::umask(previous); });
}

auto redirectXdgHomes(const QString& root) {
  const QList<QByteArray> names{"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_STATE_HOME",
                                "XDG_CACHE_HOME"};
  QList<std::optional<QByteArray>> previous;
  for (const auto& name : names) {
    previous.append(qEnvironmentVariableIsSet(name.constData())
                        ? std::optional<QByteArray>(qgetenv(name.constData()))
                        : std::nullopt);
    qputenv(name.constData(), (root + '/' + QString::fromLatin1(name).toLower()).toUtf8());
  }
  return qScopeGuard([names, previous] {
    for (qsizetype i = 0; i < names.size(); ++i) {
      if (previous[i])
        qputenv(names[i].constData(), *previous[i]);
      else
        qunsetenv(names[i].constData());
    }
  });
}
} // namespace

// An earlier version left the library, settings and caches readable by other users.
// Startup tightens them without changing the umask that games inherit.
void CoreTests::privateStorageTightensExistingFolders() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const auto umaskGuard = permissiveUmask();
  const auto homes = redirectXdgHomes(temp.path());
  const QString data = temp.filePath("xdg_data_home/omakade");
  const QString config = temp.filePath("xdg_config_home/omakade");
  const QString qtCache = temp.filePath("xdg_cache_home/Omakade");
  QVERIFY(QDir().mkpath(data));
  QVERIFY(QDir().mkpath(config));
  QVERIFY(QDir().mkpath(qtCache));
  const QStringList files{data + "/library.sqlite3", data + "/library.sqlite3-wal",
                          data + "/library.sqlite3-shm", data + "/romm-catalog.sqlite3",
                          config + "/config.toml"};
  for (const auto& path : files)
    writeFile(path, "x");
  QVERIFY(modeOf(data) & QFile::ReadOther);
  QVERIFY(modeOf(config + "/config.toml") & QFile::ReadOther);
  // A link in the data folder is left alone rather than followed.
  const QString outside = temp.filePath("outside.txt");
  writeFile(outside, "x");
  QVERIFY(QFile::link(outside, data + "/romm-catalog.sqlite3-wal"));

  PrivateStorage::secureDefaults();

  for (const auto& folder : {data, config, temp.filePath("xdg_state_home/omakade"),
                             temp.filePath("xdg_cache_home/omakade"), qtCache,
                             // Qt's folders are created private before anything fills them.
                             temp.filePath("xdg_data_home/Omakade"),
                             temp.filePath("xdg_config_home/Omakade")})
    QCOMPARE(modeOf(folder), kPrivateFolder);
  for (const auto& path : files)
    QCOMPARE(modeOf(path), kPrivateFile);
  QVERIFY(modeOf(outside) & QFile::ReadOther);
  QCOMPARE(::umask(022), mode_t(022));
}

// New databases, their WAL files and saved settings are owner-only from the start.
void CoreTests::privateStorageCoversNewDatabaseAndSettings() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const auto umaskGuard = permissiveUmask();
  const QString path = temp.filePath("library.sqlite3");
  const QString connection = QStringLiteral("test-private-database");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QVERIFY(SessionDatabase::insertClosedSession(database, "game", "Steam", 1000, 1100, 100, 1, 1));
    QVERIFY(QFileInfo::exists(path + "-wal"));
    for (const char* suffix : {"", "-wal", "-shm"})
      QCOMPARE(modeOf(path + QLatin1String(suffix)), kPrivateFile);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  const QString settingsPath = temp.filePath("config/omakade/config.toml");
  AppSettings settings(settingsPath);
  settings.setCoverSize(61);
  QVERIFY(QFileInfo::exists(settingsPath));
  QCOMPARE(modeOf(temp.filePath("config/omakade")), kPrivateFolder);
  QCOMPARE(modeOf(settingsPath), kPrivateFile);
}

void CoreTests::sessionDaemonRejectsDuplicateOwner() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  // The daemon creates the library at login, so it must not rely on the umask either.
  const auto umaskGuard = permissiveUmask();
  const auto config = temp.filePath("config");
  const auto data = temp.filePath("data");
  QVERIFY(QDir().mkpath(config + "/omakade"));
  QFile profiles(config + "/omakade/sessiond-profiles.json");
  QVERIFY(profiles.open(QIODevice::WriteOnly));
  profiles.write(R"({"romExtensions":[],"emulators":[]})");
  profiles.close();
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("XDG_CONFIG_HOME", config);
  env.insert("XDG_DATA_HOME", data);
  env.insert("XDG_STATE_HOME", temp.filePath("state"));
  env.insert("XDG_CACHE_HOME", temp.filePath("cache"));
  env.insert("QT_FORCE_STDERR_LOGGING", "1");
  QProcess first, duplicate, restarted;
  const auto cleanup = qScopeGuard([&] {
    for (auto* child : {&first, &duplicate, &restarted}) {
      if (child->state() != QProcess::NotRunning) {
        child->kill();
        child->waitForFinished();
      }
    }
  });
  const auto executable = QCoreApplication::applicationDirPath() + "/../omakade-sessiond";
  first.setProcessEnvironment(env);
  first.start(executable, {});
  QVERIFY(first.waitForStarted());
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(data + "/omakade/library.sqlite3"), 5000);
  QCOMPARE(modeOf(data + "/omakade"), kPrivateFolder);
  QCOMPARE(modeOf(config + "/omakade"), kPrivateFolder);
  QTRY_COMPARE_WITH_TIMEOUT(modeOf(data + "/omakade/library.sqlite3"), kPrivateFile, 5000);
  duplicate.setProcessEnvironment(env);
  duplicate.start(executable, {});
  QVERIFY(duplicate.waitForFinished(5000));
  QCOMPARE(duplicate.exitCode(), 1);
  QVERIFY(duplicate.readAllStandardError().contains("recorder already running"));
  QCOMPARE(first.state(), QProcess::Running);
  const auto databasePath = data + "/omakade/library.sqlite3";
  QVERIFY(PlaySessionStore::recorderOwnsDatabase(databasePath));
  PlaySessionStore status(databasePath);
  QVERIFY(status.recorderRunning());
  QVERIFY(status.attributionSummary().contains(QStringLiteral("Dolphin")));
  QVERIFY(status.attributionSummary().contains(QStringLiteral("PCSX2")));
  QVERIFY(status.attributionSummary().contains(QStringLiteral("PPSSPP")));
  QVERIFY(status.attributionSummary().contains(QStringLiteral("Steam")));
  QSignalSpy statusChanged(&status, &PlaySessionStore::recorderStatusChanged);
  first.kill();
  QVERIFY(first.waitForFinished());
  status.refreshRecorderStatus();
  QVERIFY(!status.recorderRunning());
  QCOMPARE(statusChanged.count(), 1);
  restarted.setProcessEnvironment(env);
  restarted.start(executable, {});
  QVERIFY(restarted.waitForStarted());
  QTest::qWait(200);
  // A loaded machine can take longer than the fixed wait to reach the lock.
  QTRY_VERIFY_WITH_TIMEOUT(PlaySessionStore::recorderOwnsDatabase(databasePath), 5000);
  QCOMPARE(restarted.state(), QProcess::Running);
  status.refreshRecorderStatus();
  QVERIFY(status.recorderRunning());
  QCOMPARE(statusChanged.count(), 2);
}

// Storage that is unavailable when the recorder starts must not end recording for the
// whole session: once it comes back, the same daemon takes over the database.
void CoreTests::sessionDaemonRetriesUnavailableStorage() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const auto config = temp.filePath("config");
  const auto data = temp.filePath("data");
  const auto runtime = temp.filePath("runtime");
  QVERIFY(QDir().mkpath(config + "/omakade"));
  QVERIFY(QDir().mkpath(data));
  QVERIFY(QDir().mkpath(runtime));
  QVERIFY(QFile::setPermissions(runtime, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                             QFileDevice::ExeOwner));
  QFile profiles(config + "/omakade/sessiond-profiles.json");
  QVERIFY(profiles.open(QIODevice::WriteOnly));
  profiles.write(R"({"romExtensions":[],"emulators":[]})");
  profiles.close();
  // A file where the data directory belongs makes the storage unavailable.
  QFile blocker(data + "/omakade");
  QVERIFY(blocker.open(QIODevice::WriteOnly));
  blocker.write("not a directory");
  blocker.close();
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("XDG_CONFIG_HOME", config);
  env.insert("XDG_DATA_HOME", data);
  env.insert("XDG_STATE_HOME", temp.filePath("state"));
  env.insert("XDG_CACHE_HOME", temp.filePath("cache"));
  env.insert("XDG_RUNTIME_DIR", runtime);
  env.insert("QT_FORCE_STDERR_LOGGING", "1");
  QProcess daemon;
  const auto cleanup = qScopeGuard([&] {
    if (daemon.state() != QProcess::NotRunning) {
      daemon.kill();
      daemon.waitForFinished();
    }
  });
  daemon.setProcessEnvironment(env);
  daemon.start(QCoreApplication::applicationDirPath() + "/../omakade-sessiond", {});
  QVERIFY(daemon.waitForStarted());
  QByteArray log;
  QTRY_VERIFY_WITH_TIMEOUT((log += daemon.readAllStandardError()).contains("retrying"), 5000);
  QVERIFY(log.contains("could not create the data directory"));
  const auto databasePath = data + "/omakade/library.sqlite3";
  QVERIFY(!PlaySessionStore::recorderOwnsDatabase(databasePath));
  QVERIFY(blocker.remove());
  QTRY_VERIFY_WITH_TIMEOUT(PlaySessionStore::recorderOwnsDatabase(databasePath), 15000);
  // The lock is taken just before the database is opened.
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(databasePath), 5000);
  QCOMPARE(daemon.state(), QProcess::Running);
}

void CoreTests::selectedMetadataStaysFirstInQueue() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  metadata.m_busy = true; // An unrelated request is still in flight.
  metadata.m_active = {{"metadataKey", "in-flight"}};
  metadata.m_queue.enqueue({{"metadataKey", "other"}, {"system", "snes"}});
  metadata.m_queue.enqueue({{"metadataKey", "selected"}, {"system", "switch"}});
  metadata.inspect({{"metadataKey", "selected"}, {"system", "switch"}});
  QVERIFY(metadata.selectedBusy());
  QCOMPARE(metadata.m_queue.head().value("metadataKey").toString(), QString("selected"));
  // Even visible games must not displace the open details page.
  QStandardItemModel visible(1, 1);
  visible.setData(visible.index(0, 0), "other", GameRoles::MetadataKey);
  metadata.m_visible = &visible;
  metadata.promoteVisibleGames();
  QCOMPARE(metadata.m_queue.head().value("metadataKey").toString(), QString("selected"));
}

void CoreTests::metadataHeroUsesProviderImageIds() {
  const auto matches = GameMetadata::parseMatches(R"([{"id":426,"name":"Example",
    "platforms":[19],"artworks":[{"image_id":"ad_scan","width":1920,"height":1080}],
    "screenshots":[
      {"image_id":"../invalid","width":1920,"height":1080},
      {"image_id":"portrait","width":900,"height":1600},
      {"image_id":"strip","width":1920,"height":200},
      {"image_id":"unknown_dimensions"},
      {"image_id":"animated","width":1920,"height":1080,"animated":true},
      {"image_id":"retro","width":256,"height":224},
      {"image_id":"z_scene","width":1280,"height":720},
      {"image_id":"a_scene","width":1280,"height":720}]}])", {19});
  const auto match = matches.first().toMap();
  QCOMPARE(match.value("heroUrl").toString(),
           QString("https://images.igdb.com/igdb/image/upload/t_1080p/a_scene.jpg"));
  QCOMPARE(match.value("heroKind").toString(), QString("screenshot"));
  QCOMPARE(match.value("heroWidth").toInt(), 1280);
  QCOMPARE(match.value("heroHeight").toInt(), 720);
  const auto reordered = GameMetadata::parseMatches(R"([{"id":426,"name":"Example",
    "platforms":[19],"screenshots":[
    {"image_id":"a_scene","width":1280,"height":720},
    {"image_id":"z_scene","width":1280,"height":720}]}])", {19}).first().toMap();
  QCOMPARE(reordered.value("heroUrl"), match.value("heroUrl"));
  auto invalid = GameMetadata::parseMatches(R"([{"id":1,"name":"Example","platforms":[19],
    "artworks":[{"image_id":"ad_scan","width":1920,"height":1080}],
    "screenshots":[{"image_id":"https://example.com/image","width":1280,"height":720}]}])", {19}).first().toMap();
  QVERIFY(!invalid.contains("heroUrl"));
  auto retro = GameMetadata::parseMatches(R"([{"id":1,"name":"Example","platforms":[19],
    "screenshots":[{"image_id":"retro","width":256,"height":224}]}])", {19}).first().toMap();
  QVERIFY(retro.contains("heroUrl"));
  QVERIFY(GameMetadata::searchQuery("Example", "snes").contains("screenshots.width"));
  QVERIFY(!GameMetadata::searchQuery("Example", "snes").contains("artworks.image_id"));
}

void CoreTests::sourceArtworkDoesNotDiscardDownloadedPortrait() {
  QTemporaryDir temp;
  const QString portrait = temp.filePath("portrait.png");
  const QString source = temp.filePath("source.png");
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QVERIFY(image.save(portrait));
  QVERIFY(image.save(source));
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  metadata.m_gridKey = "test-only";
  metadata.m_active = {{"metadataKey", "example"}, {"source", "RetroArch"},
                       {"system", "nes"}, {"sourceCoverPath", source}};
  metadata.persist("example", {{"portrait", portrait}, {"gridCoverId", 42}});
  metadata.gridSearch();
  QCOMPARE(metadata.entry("example").value("portrait").toString(), portrait);
  QCOMPARE(metadata.entry("example").value("gridCoverId").toInt(), 42);
  QVERIFY(QFileInfo::exists(portrait));
}

void CoreTests::explicitMetadataRefreshBypassesQueryCache() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  const QByteArray query = "fields name; where id = 42;";
  const QByteArray cacheKey = "games:" + query;
  metadata.m_queryCache.insert(cacheKey, "[]");
  metadata.m_active = {{"metadataKey", "example"}, {"refreshDetails", true}};
  metadata.requestIgdb(query, "games", "games");
  QVERIFY(!metadata.m_queryCache.contains(cacheKey));
}

void CoreTests::sessionRecorderSeparatesGamesWithinOneProcess() {
  const QString connection = "test-recorder-game-switch";
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, ":memory:", connection));
    qint64 ms = 0;
    SessionRecorder recorder(database, [&] { return ms; });
    SessionMatch match{.pid = 10, .procStart = 100, .emulator = "Example",
                       .rescanSource = "RetroArch", .gamePath = "/games/first.nes"};
    recorder.sync({match}, 1000);
    ms = 60000;
    match.gamePath = "/games/second.nes";
    recorder.sync({match}, 1060);
    QCOMPARE(recorder.activeCount(), 1);
    ms = 90000;
    recorder.sync({}, 1090);
    const auto totals = SessionDatabase::trackedSecondsByPath(database);
    QCOMPARE(totals.value("/games/first.nes"), qint64(60));
    QCOMPARE(totals.value("/games/second.nes"), qint64(30));
    QCOMPARE(SessionDatabase::openSessions(database).size(), 0);
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::settingsReportWriteFailuresAndRecover() {
  QTemporaryDir temp;
  const QString path = temp.filePath("config.toml");
  AppSettings settings(path);
  settings.setReducedMotion(true);
  QVERIFY(QFileInfo::exists(path));
  QSignalSpy failures(&settings, &AppSettings::saveFailed);
  QVERIFY(QFile::remove(path));
  QVERIFY(QDir().mkdir(path)); // Portable write failure, including when run as root.
  settings.setReducedMotion(false);
  QCOMPARE(failures.count(), 1);
  QVERIFY(!failures.first().first().toString().isEmpty());
  QVERIFY(QDir().rmdir(path));
  settings.setArtworkCacheLimitMb(512);
  QCOMPARE(failures.count(), 1);
  AppSettings reloaded(path);
  QCOMPARE(reloaded.artworkCacheLimitMb(), 512);
  QVERIFY(!reloaded.reducedMotion());
}

void CoreTests::invalidMetadataResponseKeepsDataAndReportsFailure() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  metadata.persist("example", {{"igdbId", 42}, {"summary", "Existing description"}, {"v", 4}});
  metadata.m_selected = {{"metadataKey", "example"}};
  metadata.m_active = metadata.m_selected;
  metadata.m_busy = true;
  metadata.m_igdbStage = "games";
  metadata.matchResult("invalid JSON", {});
  QCOMPARE(metadata.entry("example").value("summary").toString(), QString("Existing description"));
  QVERIFY(metadata.selectedStatus().contains("Couldn't refresh"));
}

void CoreTests::processDiscoveryStaysWithinCurrentUser() {
  bool foundSelf = false;
  for (const auto& process : ProcFs::listProcesses()) {
    const QFileInfo info(QStringLiteral("/proc/%1").arg(process.pid));
    if (!info.exists()) continue; // An unrelated short-lived process may have exited.
    QCOMPARE(info.ownerId(), static_cast<uint>(geteuid()));
    foundSelf = foundSelf || process.pid == QCoreApplication::applicationPid();
  }
  QVERIFY(foundSelf);
}

void CoreTests::broadCatalogSearchRetriesExactTitle() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  metadata.m_active = {{"metadataKey", "example"}, {"title", "Super Mario World (NA)"},
                       {"system", "snes"}};
  metadata.m_selected = metadata.m_active;
  QVERIFY(metadata.persist("example", {{"igdbId", 1070}, {"identityAmbiguous", true},
                                        {"matchVersion", 4}, {"portrait", "/kept/cover.png"}}));
  QFile broad(QString(OMAKADE_FIXTURE_DIR) + "/regional-metadata/smw-broad.json");
  QFile exact(QString(OMAKADE_FIXTURE_DIR) + "/regional-metadata/smw-exact.json");
  QVERIFY(broad.open(QIODevice::ReadOnly));
  QVERIFY(exact.open(QIODevice::ReadOnly));
  const auto query = GameMetadata::aliasSearchQuery("Super Mario World (NA)", "snes");
  metadata.m_queryCache.insert("games:" + query, exact.readAll());
  metadata.m_busy = true;
  metadata.m_igdbStage = "games";
  metadata.matchResult(broad.readAll(), {});
  QVERIFY(metadata.m_aliasRetried);
  QCOMPARE(metadata.m_igdbStage, QString("aliases"));
  QTRY_VERIFY(!metadata.entry("example").value("identityAmbiguous").toBool());
  QCOMPARE(metadata.entry("example").value("igdbId").toInt(), 1070);
  QCOMPARE(metadata.entry("example").value("portrait").toString(), QString("/kept/cover.png"));
  QCOMPARE(metadata.entry("example").value("matchVersion").toInt(), GameMetadata::kMatchVersion);
}

void CoreTests::ambiguousMetadataNeverUsesPopularity() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  const QVariantMap original{{"igdbId", 42},
                             {"summary", "Cached description"},
                             {"portrait", "/cached/cover.png"},
                             {"matchVersion", 3}};
  metadata.persist("example", original);
  metadata.m_selected = {{"metadataKey", "example"}, {"title", "Example"}, {"system", "nes"}};
  metadata.m_active = metadata.m_selected;
  const QByteArray response =
      R"([{"id":42,"name":"Example","platforms":[18],"total_rating_count":1},
                                  {"id":99,"name":"Example","platforms":[18],"total_rating_count":99999}])";
  for (int attempt = 0; attempt < 2; ++attempt) {
    metadata.m_busy = true;
    metadata.m_igdbStage = "aliases";
    metadata.m_aliasRetried = true; // Still ambiguous after the exact catalogue query.
    metadata.matchResult(response, {});
    const auto saved = metadata.entry("example");
    QCOMPARE(saved.value("igdbId").toInt(), 42);
    QCOMPARE(saved.value("portrait"), original.value("portrait"));
    QCOMPARE(saved.value("summary"), original.value("summary"));
    QVERIFY(saved.value("identityAmbiguous").toBool());
    QCOMPARE(metadata.candidates().size(), 2);
    QVERIFY(metadata.selectedStatus().contains("Multiple editions"));
  }
  auto selected = original;
  selected["manualMatch"] = true;
  metadata.persist("example", selected);
  metadata.m_busy = true;
  metadata.matchResult(response, {});
  QCOMPARE(metadata.entry("example").value("igdbId").toInt(), 42);
  QVERIFY(metadata.entry("example").value("manualMatch").toBool());
  QVERIFY(!metadata.entry("example").value("identityAmbiguous").toBool());
}

void CoreTests::storefrontTiesPreferTheOriginal() {
  // Epic Games installs carry no system, so they are searched as PC games. IGDB's exact query
  // ties for both of these; 1.20 marked them "Multiple editions match" with no artwork.
  struct Case {
    const char* file;
    const char* title;
    const char* source;
    int expected;
  };
  const Case cases[] = {
      {"storefront-fortnite.json", "Fortnite", "Epic Games", 1905},
      {"storefront-graveyard-keeper.json", "Graveyard Keeper", "Epic Games", 27384},
      {"storefront-graveyard-keeper.json", "Graveyard Keeper", "GOG", 27384},
      // A game made locally is never someone else's catalogue entry.
      {"storefront-graveyard-keeper.json", "Graveyard Keeper", "Game Vibes", 0},
  };
  for (const auto& test : cases) {
    QTemporaryDir temp;
    GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
    metadata.m_active = {{"metadataKey", "game"}, {"title", test.title},
                         {"system", ""}, {"source", test.source}};
    metadata.m_selected = metadata.m_active;
    QFile fixture(QString(OMAKADE_FIXTURE_DIR) + "/regional-metadata/" + test.file);
    QVERIFY(fixture.open(QIODevice::ReadOnly));
    metadata.m_busy = true;
    metadata.m_igdbStage = "aliases";
    metadata.m_aliasRetried = true;
    metadata.matchResult(fixture.readAll(), {});
    const auto saved = metadata.entry("game");
    if (test.expected == 0) {
      QVERIFY(saved.value("identityAmbiguous").toBool());
      QCOMPARE(metadata.candidates().size(), 2);
      continue;
    }
    QVERIFY2(!saved.value("identityAmbiguous").toBool(), test.file);
    QCOMPARE(saved.value("igdbId").toInt(), test.expected);
    QCOMPARE(saved.value("matchStatus").toString(), QString("Matched to IGDB"));
    QCOMPARE(saved.value("matchVersion").toInt(), GameMetadata::kMatchVersion);
  }

  // An entry left ambiguous by the previous rules is identified again on the next pass rather
  // than waiting out the 30-day freshness window.
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  QVERIFY(GameMetadata::needsIdentifying(
      {{"identityAmbiguous", true}, {"matchVersion", 6}, {"updated", now - 60}}, now));

  const auto game = [](qint64 id, const char* title, int type, int ratings, qint64 parent = 0) {
    return QVariant(QVariantMap{{"id", id}, {"title", title}, {"gameType", type},
                                {"ratingCount", ratings}, {"versionParent", parent}});
  };
  const auto ids = [](const QVariantList& list) {
    QList<qint64> result;
    for (const auto& item : list) result.append(item.toMap().value("id").toLongLong());
    return result;
  };
  // An edition whose parent is listed is the same game.
  QCOMPARE(ids(GameMetadata::preferStorefrontOriginal(
               {game(1, "Game", 0, 0), game(2, "Game", 0, 0, 1)}, "Game")),
           QList<qint64>{1});
  // A port is dropped only when the original itself is listed.
  QCOMPARE(ids(GameMetadata::preferStorefrontOriginal(
               {game(1, "Game", 11, 0), game(2, "Game", 11, 0)}, "Game")),
           (QList<qint64>{1, 2}));
  // Separate games need an overwhelming, well-rated lead to be told apart.
  QCOMPARE(ids(GameMetadata::preferStorefrontOriginal(
               {game(1, "Game", 0, 90), game(2, "Game", 0, 10)}, "Game")),
           (QList<qint64>{1, 2}));
  QCOMPARE(ids(GameMetadata::preferStorefrontOriginal(
               {game(1, "Game", 0, 9), game(2, "Game", 0, 0)}, "Game")),
           (QList<qint64>{1, 2}));
  QCOMPARE(ids(GameMetadata::preferStorefrontOriginal(
               {game(1, "Game", 0, 0), game(2, "Game", 0, 100)}, "Game")),
           QList<qint64>{2});
  // A candidate found only through an alternative name is a different game: no ranking.
  QCOMPARE(ids(GameMetadata::preferStorefrontOriginal(
               {game(1, "Game", 0, 100), game(2, "Other Game", 0, 0)}, "Game")),
           (QList<qint64>{1, 2}));
}

void CoreTests::metadataWriteFailureIsRetryable() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  QVERIFY(metadata.persist("example", {{"summary", "Original"}}));
  QSqlQuery query(metadata.m_database);
  QVERIFY(query.exec("CREATE TRIGGER deny_metadata BEFORE INSERT ON game_metadata "
                     "BEGIN SELECT RAISE(ABORT, 'test disk failure'); END"));
  metadata.m_selected = {{"metadataKey", "example"}};
  metadata.m_active = metadata.m_selected;
  metadata.m_busy = true;
  metadata.m_manual = true;
  metadata.acceptMatch({{"id", 42}, {"title", "Example"}, {"summary", "Chosen description"}});
  QVERIFY(!metadata.busy());
  QCOMPARE(metadata.entry("example").value("summary").toString(), QString("Original"));
  QVERIFY(metadata.status().contains("Could not save"));
  QVERIFY(metadata.selectedStatus().contains("could not be saved"));
  QVERIFY(metadata.m_pendingWrites.value("example").value("manualMatch").toBool());
  metadata.refreshSelected(); // Failure remains pending and does not claim success.
  QVERIFY(metadata.status().contains("Could not save"));
  QVERIFY(query.exec("DROP TRIGGER deny_metadata"));
  metadata.refreshSelected();
  QCOMPARE(metadata.entry("example").value("summary").toString(), QString("Chosen description"));
  QVERIFY(metadata.entry("example").value("manualMatch").toBool());
  QVERIFY(metadata.m_pendingWrites.isEmpty());
  QCOMPARE(metadata.status(), QString("Game metadata saved"));
}

void CoreTests::backupPreservesIdentificationChoices() {
  QTemporaryDir sourceRoot, targetRoot;
  const QString source = sourceRoot.filePath("library.sqlite3");
  const QString target = targetRoot.filePath("library.sqlite3");
  const QString key =
      QString("RetroArch") + QChar::Null + "core" + QChar::Null + "/roms/example.nes";
  const QString rejectedKey =
      QString("RetroArch") + QChar::Null + "core" + QChar::Null + "/roms/unknown.nes";
  {
    GameMetadata metadata(source, nullptr);
    QVERIFY(metadata.persist(key, {{"igdbId", 42},
                                   {"manualMatch", true},
                                   {"portrait", "/private/cache/cover.jpg"},
                                   {"summary", "Cached"}}));
    QVERIFY(metadata.persist(rejectedKey, {{"rejected", true}}));
    QVERIFY(metadata.persist("automatic", {{"igdbId", 99}, {"summary", "Regenerable"}}));
  }
  BackupPayload snapshot;
  QString error;
  QVERIFY2(BackupSnapshot::capture(source, {}, &snapshot, &error), qPrintable(error));
  QCOMPARE(snapshot.library.value("game_metadata").toArray().size(), 2);
  const auto serialized = QJsonDocument(snapshot.library).toJson();
  QVERIFY(!serialized.contains("/private/cache"));
  QVERIFY(!serialized.contains("Cached"));
  const QString archive = sourceRoot.filePath("choices.omakade-backup");
  QVERIFY2(BackupArchive::write(archive, snapshot, &error), qPrintable(error));
  BackupPayload restored;
  QVERIFY2(BackupArchive::read(archive, &restored, &error), qPrintable(error));
  for (auto mode : {BackupDatabase::Mode::Merge, BackupDatabase::Mode::Replace}) {
    QVERIFY2(BackupDatabase::restore(target, restored, mode, &error), qPrintable(error));
    GameMetadata metadata(target, nullptr);
    QCOMPARE(metadata.entry(key).value("igdbId").toInt(), 42);
    QVERIFY(metadata.entry(key).value("manualMatch").toBool());
    QVERIFY(metadata.entry(rejectedKey).value("rejected").toBool());
    QVERIFY(!metadata.entry(key).contains("portrait"));
  }
  // A legacy archive without this table must not erase decisions on replacement.
  restored.library.remove("game_metadata");
  QVERIFY2(BackupDatabase::restore(target, restored, BackupDatabase::Mode::Replace, &error),
           qPrintable(error));
  {
    GameMetadata metadata(target, nullptr);
    QVERIFY(metadata.entry(key).value("manualMatch").toBool());
  }
  auto invalid = snapshot;
  invalid.library["game_metadata"] = QJsonArray{QJsonObject{
      {"game_key", key},
      {"payload", "{\"manualMatch\":true,\"igdbId\":42,\"portrait\":\"/arbitrary/path\"}"}}};
  QVERIFY(!BackupArchive::validate(invalid, &error));
}

void CoreTests::backupIncludesCurrentPreferences() {
  QTemporaryDir temp;
  AppSettings source(temp.filePath("source.toml"));
  source.setLibrarySortMode(5);
  source.setCoverSize(130);
  source.setCouchCoverSize(80);
  source.setDolphinEnabled(true);
  source.setTrackPlaySessions(false);
  source.setConsoleLayout("nes", "card");
  source.setRomFolders({"/offline/roms|nes"});
  BackupPayload payload;
  payload.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
  payload.settings = source.backupSettings();
  QString error;
  QVERIFY2(BackupArchive::validate(payload, &error), qPrintable(error));
  AppSettings target(temp.filePath("target.toml"));
  QVERIFY(target.applyBackupSettings(payload.settings, true));
  QCOMPARE(target.backupSettings(), source.backupSettings());
  source.setLibrarySortMode(4);
  payload.settings = source.backupSettings();
  QVERIFY2(BackupArchive::validate(payload, &error), qPrintable(error));
  QVERIFY(target.applyBackupSettings({{"reduced_motion", true}}, true));
  QCOMPARE(target.coverSize(), 130); // Older archives have no choice for new preferences.
  QCOMPARE(target.romFolders(), source.romFolders());
  payload.settings["cover_size"] = 10000;
  QVERIFY(!BackupArchive::validate(payload, &error));
}

void CoreTests::sharedCoverBudgetProtectsReferencedArtwork() {
  QTemporaryDir temp;
  const QString steam = temp.path();
  const QString retro = temp.filePath("libretro");
  QVERIFY(QDir().mkpath(retro));
  const QString activeSteam = temp.filePath("active.jpg");
  const QString activeRetro = retro + "/active.jpg";
  const QString staleSteam = temp.filePath("stale.jpg");
  const QString staleRetro = retro + "/stale.jpg";
  for (const auto& path : {activeSteam, activeRetro, staleSteam, staleRetro})
    writeFile(path, QByteArray(100, 'x'));
  QCOMPARE(CoverCachePolicy::prune(steam, steam, 1, {activeSteam}), 300);
  QVERIFY(QFileInfo::exists(activeSteam));
  QVERIFY(QFileInfo::exists(activeRetro));
  QVERIFY(QFileInfo::exists(staleRetro)); // A source cannot remove another model's file.
  QVERIFY(!QFileInfo::exists(staleSteam));
  QCOMPARE(CoverCachePolicy::prune(steam, retro, 1, {activeRetro}), 200);
  QVERIFY(QFileInfo::exists(activeRetro));
  QVERIFY(!QFileInfo::exists(staleRetro));
  QCOMPARE(CoverCachePolicy::prune(steam, steam, 1, {activeSteam}), 200);
}

void CoreTests::precisePlaytimeSortsAndNotifies() {
  QTemporaryDir temp;
  QStandardItemModel source(2, 1);
  source.setItemRoleNames(GameRoles::names());
  for (int row = 0; row < 2; ++row) {
    const auto index = source.index(row, 0);
    source.setData(index, row == 0 ? "Alpha" : "Zulu", GameRoles::Title);
    source.setData(index, "Example", GameRoles::Source);
    source.setData(index, QString::number(row), GameRoles::AppId);
    source.setData(index, 0, GameRoles::Hours);
    source.setData(index, row == 0 ? 300 : 2700, GameRoles::PlaytimeSeconds);
  }
  UnifiedGameModel games(temp.filePath("library.sqlite3"));
  games.addSourceModel(&source);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setSortMode(LibraryFilterModel::SortMode::Playtime);
  QCOMPARE(library.index(0, 0).data(GameRoles::Title).toString(), QString("Zulu"));
  QCOMPARE(library.index(0, 0).data(GameRoles::PlaytimeText).toString(), QString("45m"));
  QSignalSpy changed(&games, &QAbstractItemModel::dataChanged);
  source.setData(source.index(0, 0), 3900, GameRoles::PlaytimeSeconds);
  QVERIFY(!changed.isEmpty());
  QVERIFY(changed.last().at(2).value<QList<int>>().contains(GameRoles::PlaytimeText));
  QCOMPARE(library.index(0, 0).data(GameRoles::Title).toString(), QString("Alpha"));
  QCOMPARE(library.index(0, 0).data(GameRoles::PlaytimeText).toString(), QString("1h 5m"));
  QCOMPARE(GameRoles::formatPlaytime(0), QString("0m"));
  QCOMPARE(GameRoles::formatPlaytime(59), QString("<1m"));
  QCOMPARE(GameRoles::formatPlaytime(3600), QString("1h"));
}

void CoreTests::installedSortOrdersTiesAndTracksChanges() {
  QStandardItemModel source(5, 1);
  source.setItemRoleNames(GameRoles::names());
  const auto initialize = [&source](int row, const QString& title, const QString& appId,
                                    std::optional<bool> installed) {
    const QModelIndex index = source.index(row, 0);
    source.setData(index, title, GameRoles::Title);
    source.setData(index, QStringLiteral("Example"), GameRoles::Source);
    source.setData(index, appId, GameRoles::AppId);
    if (installed.has_value()) source.setData(index, *installed, GameRoles::Installed);
  };
  initialize(0, QStringLiteral("Zulu"), QStringLiteral("zulu"), false);
  initialize(1, QStringLiteral("Beta"), QStringLiteral("beta-installed"), true);
  initialize(2, QStringLiteral("Alpha"), QStringLiteral("alpha"), true);
  initialize(3, QStringLiteral("Gamma"), QStringLiteral("gamma-missing"), std::nullopt);
  initialize(4, QStringLiteral("Beta"), QStringLiteral("beta-missing"), false);

  LibraryFilterModel library;
  library.setSourceModel(&source);
  library.setAvailability(LibraryFilterModel::Availability::AllGames);
  library.setSortMode(LibraryFilterModel::SortMode::Installed);

  const auto values = [&library](int role) {
    QStringList result;
    for (int row = 0; row < library.rowCount(); ++row)
      result.append(library.index(row, 0).data(role).toString());
    return result;
  };
  QCOMPARE(values(GameRoles::Title), QStringList({"Alpha", "Beta", "Gamma", "Beta", "Zulu"}));
  QCOMPARE(values(GameRoles::AppId),
           QStringList({"alpha", "beta-installed", "gamma-missing", "beta-missing", "zulu"}));

  library.setAvailability(LibraryFilterModel::Availability::Installed);
  QCOMPARE(values(GameRoles::Title), QStringList({"Alpha", "Beta", "Gamma"}));
  QCOMPARE(values(GameRoles::AppId),
           QStringList({"alpha", "beta-installed", "gamma-missing"}));

  library.setAvailability(LibraryFilterModel::Availability::AllGames);
  QVERIFY(source.setData(source.index(2, 0), false, GameRoles::Installed));
  QCOMPARE(values(GameRoles::Title), QStringList({"Beta", "Gamma", "Alpha", "Beta", "Zulu"}));
  QCOMPARE(values(GameRoles::AppId),
           QStringList({"beta-installed", "gamma-missing", "alpha", "beta-missing", "zulu"}));
  QVERIFY(source.setData(source.index(2, 0), true, GameRoles::Installed));
  QCOMPARE(values(GameRoles::Title), QStringList({"Alpha", "Beta", "Gamma", "Beta", "Zulu"}));
  QCOMPARE(values(GameRoles::AppId),
           QStringList({"alpha", "beta-installed", "gamma-missing", "beta-missing", "zulu"}));
}

void CoreTests::sessionWriteFailureKeepsOriginalBoundary() {
  const QString connection = "session-write-failure";
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, ":memory:", connection));
    qint64 now = 0;
    SessionRecorder recorder(database, [&] { return now; });
    const SessionMatch match{
        .pid = 10, .procStart = 100, .emulator = "Example", .gamePath = "/games/example.nes"};
    recorder.sync({match}, 1000);
    QSqlQuery query(database);
    QVERIFY(query.exec("CREATE TRIGGER deny_session BEFORE UPDATE ON play_sessions "
                       "BEGIN SELECT RAISE(ABORT, 'test storage failure'); END"));
    now = 30000;
    recorder.sync({match}, 1030);
    QVERIFY(recorder.takeStorageFailure());
    now = 60000;
    recorder.sync({}, 1060);
    QVERIFY(recorder.takeStorageFailure());
    QCOMPARE(recorder.activeCount(), 0);
    QCOMPARE(recorder.pendingCloseCount(), 1);
    now = 65000;
    recorder.endAll(1065); // A later toggle cannot change the original end boundary.
    QCOMPARE(recorder.pendingCloseCount(), 1);
    QVERIFY(query.exec("DROP TRIGGER deny_session"));
    now = 90000;
    recorder.sync({}, 1090);
    QCOMPARE(recorder.pendingCloseCount(), 0);
    QVERIFY(query.exec("SELECT ended_at,seconds FROM play_sessions"));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toLongLong(), 1060);
    QCOMPARE(query.value(1).toLongLong(), 60);
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::artworkWriteBatchRollsBackAndRemainsPending() {
  const QString connection = "artwork-write-failure";
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
    database.setDatabaseName(":memory:");
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec("CREATE TABLE artwork(id TEXT PRIMARY KEY, path TEXT)"));
    QVERIFY(query.exec("INSERT INTO artwork VALUES('a','old'),('b','old')"));
    QVERIFY(query.exec("CREATE TRIGGER deny_artwork BEFORE UPDATE ON artwork WHEN NEW.id='b' "
                       "BEGIN SELECT RAISE(ABORT, 'test storage failure'); END"));
    QHash<QString, QString> pending{{"a", "new-a"}, {"b", "new-b"}};
    const QString statement = "UPDATE artwork SET path=? WHERE id=?";
    QVERIFY(!ArtworkPersistence::flush(database, statement, pending));
    QCOMPARE(pending.size(), 2);
    QVERIFY(query.exec("SELECT count(*) FROM artwork WHERE path='old'"));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 2);
    QVERIFY(query.exec("DROP TRIGGER deny_artwork"));
    QVERIFY(ArtworkPersistence::flush(database, statement, pending));
    QVERIFY(pending.isEmpty());
    QVERIFY(query.exec("SELECT path FROM artwork WHERE id='a'"));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), QString("new-a"));
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::metadataRecognizesProviderAliases() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  metadata.m_active = {{"metadataKey", "example"},
                       {"title", "Regional Title (USA)"},
                       {"system", "nes"},
                       {"installPath", "/roms/Regional Title (USA, Rev 1).nes"}};
  metadata.m_selected = metadata.m_active;
  QVERIFY(metadata.persist("example", {{"igdbId", 1}, {"portrait", "/cached/portrait.jpg"}}));
  metadata.m_busy = true;
  metadata.m_igdbStage = "games";
  metadata.matchResult(R"([{"id":42,"name":"Original Title","platforms":[18],
      "alternative_names":[{"name":"Regional Title","comment":"North American title"}],
      "game_localizations":[{"name":"Another Title","region":{"name":"Japan","identifier":"ja-JP"}}]}])",
                       {});
  const auto saved = metadata.entry("example");
  QCOMPARE(saved.value("igdbId").toInt(), 42);
  QCOMPARE(saved.value("title").toString(), QString("Original Title"));
  QCOMPARE(saved.value("localTitle").toString(), QString("Regional Title (USA)"));
  QCOMPARE(saved.value("romFilename").toString(), QString("Regional Title (USA, Rev 1).nes"));
  QCOMPARE(saved.value("portrait").toString(), QString("/cached/portrait.jpg"));
  QVERIFY(saved.value("aliases").toStringList().contains("Regional Title"));
  QCOMPARE(
      saved.value("localizations").toList().first().toMap().value("regionIdentifier").toString(),
      QString("ja-JP"));
  const auto query = GameMetadata::aliasSearchQuery("Regional Title (USA)", "nes");
  QVERIFY(query.contains("alternative_names.name ~ \"Regional Title\""));
  QVERIFY(query.contains("game_localizations.name ~"));
  QVERIFY(query.contains("platforms = (18"));
}

void CoreTests::backupPlayHistoryHasSafeMergeAndRecorderGuard() {
  QTemporaryDir sourceRoot, targetRoot;
  const QString source = sourceRoot.filePath("library.sqlite3");
  const QString target = targetRoot.filePath("library.sqlite3");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, source, "backup-history-source"));
    const qint64 id =
        SessionDatabase::beginSession(database, "/games/a.nes", "Example", 1000, 100, 200);
    QVERIFY(id > 0);
    QVERIFY(SessionDatabase::updateProgress(database, id, 45, 1045));
    SessionDatabase::captureBaseline(database, "/games/a.nes", 100, 1045);
    const qint64 other =
        SessionDatabase::beginSession(database, "/games/b.nes", "Example", 2000, 101, 201);
    QVERIFY(SessionDatabase::endSession(database, other, 2060, 60));
    // An older recorder omits session_key during a rolling upgrade.
    QSqlQuery legacyWriter(database);
    QVERIFY(legacyWriter.exec("INSERT INTO play_sessions(game_path,source,started_at,ended_at) "
                              "VALUES('/games/legacy.nes','Old recorder',500,501)"));
    QVERIFY(legacyWriter.exec(
        "SELECT session_key FROM play_sessions WHERE game_path='/games/legacy.nes'"));
    QVERIFY(legacyWriter.next());
    QVERIFY(!legacyWriter.value(0).toString().isEmpty());
    legacyWriter.finish();
    // Simulate an old row before stable IDs were introduced, then migrate twice.
    QSqlQuery query(database);
    QVERIFY(query.exec("UPDATE play_sessions SET session_key=NULL WHERE game_path='/games/b.nes'"));
    QVERIFY(SessionDatabase::ensureSchema(database));
    QVERIFY(query.exec("SELECT session_key FROM play_sessions WHERE game_path='/games/b.nes'"));
    QVERIFY(query.next());
    const QString stable = query.value(0).toString();
    query.finish();
    QVERIFY(!stable.isEmpty());
    QVERIFY(SessionDatabase::ensureSchema(database));
    QVERIFY(query.exec("SELECT session_key FROM play_sessions WHERE game_path='/games/b.nes'"));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), stable);
  }
  QSqlDatabase::removeDatabase("backup-history-source");
  BackupPayload snapshot;
  QString error;
  QVERIFY2(BackupSnapshot::capture(source, {}, &snapshot, &error), qPrintable(error));
  QCOMPARE(snapshot.library.value("play_sessions").toArray().size(), 3);
  for (const auto& value : snapshot.library.value("play_sessions").toArray()) {
    const auto row = value.toObject();
    QVERIFY(row.value("ended_at").toInteger() > 0);
    QVERIFY(!row.contains("pid"));
    if (row.value("game_path").toString() == "/games/a.nes")
      QCOMPARE(row.value("ended_at").toInteger(), 1045);
  }
  const QString archive = sourceRoot.filePath("history.omakade-backup");
  QVERIFY2(BackupArchive::write(archive, snapshot, &error), qPrintable(error));
  BackupPayload decoded;
  QVERIFY2(BackupArchive::read(archive, &decoded, &error), qPrintable(error));
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, target, "backup-history-target"));
    const auto id = SessionDatabase::beginSession(database, "/games/a.nes", "Local", 3000, 1, 2);
    QVERIFY(SessionDatabase::endSession(database, id, 3010, 10));
  }
  QSqlDatabase::removeDatabase("backup-history-target");
  for (int repeat = 0; repeat < 2; ++repeat) {
    QVERIFY2(BackupDatabase::restore(target, decoded, BackupDatabase::Mode::Merge, &error),
             qPrintable(error));
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, target, "backup-history-check"));
    QCOMPARE(SessionDatabase::trackedSecondsByPath(database).value("/games/a.nes"), 10);
    QCOMPARE(SessionDatabase::trackedSecondsByPath(database).value("/games/b.nes"), 60);
    QVERIFY(SessionDatabase::openSessions(database).isEmpty());
    database.close();
    database = {};
    QSqlDatabase::removeDatabase("backup-history-check");
  }
  {
    QLockFile recorder(target + ".sessiond.lock");
    recorder.setStaleLockTime(0);
    QVERIFY(recorder.tryLock(0));
    QVERIFY(!BackupDatabase::restore(target, decoded, BackupDatabase::Mode::Replace, &error));
    QVERIFY(error.contains("recorder"));
  }
  QVERIFY2(BackupDatabase::restore(target, decoded, BackupDatabase::Mode::Replace, &error),
           qPrintable(error));
  // Old backups have no authority to remove history.
  auto legacy = decoded;
  legacy.library.remove("play_sessions");
  legacy.library.remove("play_baselines");
  QVERIFY2(BackupDatabase::restore(target, legacy, BackupDatabase::Mode::Replace, &error),
           qPrintable(error));
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, target, "backup-history-final"));
    QCOMPARE(SessionDatabase::trackedSecondsByPath(database).value("/games/a.nes"), 45);
    QCOMPARE(SessionDatabase::baselinesByPath(database).value("/games/a.nes"), 55);
    QVERIFY(SessionDatabase::openSessions(database).isEmpty());
  }
  QSqlDatabase::removeDatabase("backup-history-final");
  auto invalid = decoded;
  invalid.library.remove("play_baselines");
  QVERIFY(!BackupArchive::validate(invalid, &error));
  invalid = decoded;
  auto excessive = invalid.library.value("play_sessions").toArray();
  auto row = excessive.first().toObject();
  row["seconds"] = 9007199254740991.0;
  excessive[0] = row;
  invalid.library["play_sessions"] = excessive;
  QVERIFY(!BackupArchive::validate(invalid, &error));
  QVERIFY(error.contains("duration limit"));
}

void CoreTests::metadataCacheProtectsReferencedAndPendingPortraits() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("library.sqlite3"), nullptr);
  QVERIFY(QDir().mkpath(metadata.m_cacheRoot));
  const QString kept = metadata.m_cacheRoot + "/kept.jpg";
  const QString pending = metadata.m_cacheRoot + "/pending.jpg";
  const QString unused = metadata.m_cacheRoot + "/unused.jpg";
  for (const auto& path : {kept, pending, unused})
    writeFile(path, QByteArray(100, 'x'));
  QVERIFY(metadata.persist("kept", {{"portrait", kept}}));
  metadata.m_pendingWrites.insert("pending", {{"portrait", pending}});
  metadata.m_cacheLimitBytes = 1;
  metadata.trimPortraitCache();
  QVERIFY(QFileInfo::exists(kept));
  QVERIFY(QFileInfo::exists(pending));
  QVERIFY(!QFileInfo::exists(unused));
}

void CoreTests::regionalReleaseEvidence() {
  const auto tags = RegionalMetadata::romTags("/Japan/Game (USA, Europe) (En,Ja) (Rev 1).nes");
  QCOMPARE(tags.value("regions").toStringList(), QStringList({"North America", "Europe"}));
  QCOMPARE(tags.value("languages").toStringList(), QStringList({"En", "Ja"}));
  QCOMPARE(tags.value("revisions").toStringList(), QStringList({"1"}));
  QVERIFY(RegionalMetadata::romTags("Japan Racing (Director's Cut).nes")
              .value("regions")
              .toStringList()
              .isEmpty());
  const auto matches =
      GameMetadata::parseMatches(R"([{"id":426,"name":"Final Fantasy VI","platforms":[19],
    "first_release_date":765244800,
    "alternative_names":[{"name":"Final Fantasy III","comment":"North American title"}],
    "release_dates":[
      {"date":100,"human":"1990","y":1990,"platform":18,"release_region":{"region":"north_america"}},
      {"date":765244800,"human":"Apr 02, 1994","y":1994,"platform":19,"release_region":{"region":"japan"}},
      {"date":781833600,"human":"Oct 11, 1994","y":1994,"platform":19,"release_region":{"region":"north_america"}}]}])",
                                 {19});
  QCOMPARE(matches.size(), 1);
  const auto value = matches.first().toMap();
  const auto na = RegionalMetadata::details(value, "Final Fantasy III (NA, Rev 1).sfc", {19});
  QCOMPARE(na.value("releaseLabel").toString(), QString("North America release"));
  QCOMPARE(na.value("releaseText").toString(),
           QLocale::system().toString(QDate(1994, 10, 11), QStringLiteral("MMM d, yyyy")));
  QVERIFY(na.value("titleEvidence").toStringList().join(" ").contains("North American title"));
  const auto jp = RegionalMetadata::details(value, "Final Fantasy VI (Japan).sfc", {19});
  QCOMPARE(jp.value("releaseText").toString(),
           QLocale::system().toString(QDate(1994, 4, 2), QStringLiteral("MMM d, yyyy")));
  const auto multi = RegionalMetadata::details(value, "Game (USA, Europe).sfc", {19});
  QCOMPARE(multi.value("releaseLabel").toString(), QString("First platform release"));
  const auto unknown = RegionalMetadata::details(value, "Game.sfc", {19});
  QCOMPARE(unknown.value("releaseLabel").toString(), QString("First platform release"));
  const auto other = RegionalMetadata::details(value, "Game (Japan).nds", {20});
  QCOMPARE(other.value("releaseLabel").toString(), QString("First catalog release"));
  auto month = value;
  month["releaseDates"] = QVariantList{QVariantMap{
      {"platform", 19}, {"region", "japan"}, {"date", 781833600},
      {"human", "October 1994"}, {"year", 1994}}};
  QCOMPARE(RegionalMetadata::details(month, "Game (Japan).sfc", {19}).value("releaseText").toString(),
           QLocale::system().toString(QDate(1994, 10, 11), QStringLiteral("MMMM yyyy")));
  auto partial = value;
  partial["releaseDates"] = QVariantList{QVariantMap{
      {"platform", 19}, {"region", "japan"}, {"date", 100}, {"human", "1994"}, {"year", 1994}}};
  QCOMPARE(
      RegionalMetadata::details(partial, "Game (Japan).sfc", {19}).value("releaseText").toString(),
      QString("1994"));
  partial["releaseDates"] = QVariantList{
      QVariantMap{{"platform", 19}, {"region", "japan"}, {"date", 765244800}, {"human", "1994"}}};
  partial["year"] = 1980;
  QCOMPARE(RegionalMetadata::details(partial, "Game (Japan).sfc", {19}).value("year").toInt(),
           1994);
  QVERIFY(
      GameMetadata::searchQuery("Game", "snes").contains("release_dates.release_region.region"));
}

void CoreTests::regionalCatalogRegressionMatrix() {
  struct Case {
    const char* file;
    const char* title;
    const char* system;
    int expected;
  };
  const Case cases[] = {
      {"regional-ff3.json", "Final Fantasy III (NA, Rev 1)", "snes", 426},
      {"regional-ff3-jp.json", "Final Fantasy III (Japan)", "nes", 77234},
      {"regional-ff2.json", "Final Fantasy II (USA)", "snes", 387},
      {"regional-starwing.json", "Starwing (Europe)", "snes", 8581},
      {"regional-paperboy.json", "Paperboy (USA)", "nes", 256083},
  };
  for (const auto& test : cases) {
    QTemporaryDir temp;
    const auto database = temp.filePath("library.sqlite3");
    GameMetadata metadata(database, nullptr);
    metadata.m_active = {{"metadataKey", "game"},
                         {"title", test.title},
                         {"system", test.system},
                         {"installPath", QString("/roms/") + test.title + ".rom"}};
    metadata.m_selected = metadata.m_active;
    QVERIFY(metadata.persist("game", {{"igdbId", 1}, {"portrait", "/cached/portrait.jpg"}}));
    QFile fixture(QString(OMAKADE_FIXTURE_DIR) + "/regional-metadata/" + test.file);
    QVERIFY(fixture.open(QIODevice::ReadOnly));
    metadata.m_busy = true;
    metadata.m_igdbStage = "games";
    metadata.m_aliasRetried = test.expected == 0; // The negative fixture is an exact-query tie.
    metadata.matchResult(fixture.readAll(), {});
    const auto saved = metadata.entry("game");
    QCOMPARE(saved.value("portrait").toString(), QString("/cached/portrait.jpg"));
    if (test.expected == 0) {
      QVERIFY(saved.value("identityAmbiguous").toBool());
      QCOMPARE(metadata.candidates().size(), 2);
      continue;
    }
    QCOMPARE(saved.value("igdbId").toInt(), test.expected);
    const auto details = metadata.current();
    QVERIFY(!details.value("releaseDates").toList().isEmpty());
    if (test.expected == 426) {
      QCOMPARE(details.value("releaseLabel").toString(), QString("North America release"));
      QCOMPARE(details.value("releaseText").toString(),
               QLocale::system().toString(QDate(1994, 10, 20), QStringLiteral("MMM d, yyyy")));
      QVERIFY(details.value("titleEvidence").toStringList().join(" ").contains("Final Fantasy VI"));
      // A different installation of the same identity derives its own regional date.
      metadata.m_selected["installPath"] = "/roms/Final Fantasy VI (Japan).sfc";
      QCOMPARE(metadata.current().value("releaseText").toString(),
               QLocale::system().toString(QDate(1994, 4, 2), QStringLiteral("MMM d, yyyy")));
    }
    GameMetadata reopened(database, nullptr);
    reopened.m_selected = metadata.m_selected;
    QCOMPARE(reopened.current().value("releaseText"), metadata.current().value("releaseText"));
  }
}

void CoreTests::singleGameEventsDoNotWalkTheLibrary() {
  MockGameModel mock(nullptr, 2000);
  CountingStatusSource source;
  source.setSourceModel(&mock);
  QTemporaryDir temp;
  const auto database = temp.filePath("library.sqlite3");
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  GameMetadata metadata(database, nullptr);
  games.setMetadata(&metadata);
  QCOMPARE(games.rowCount(), 2000);
  constexpr int target = 1234;
  const QString key = games.index(target).data(GameRoles::MetadataKey).toString();
  const QString gameSource = source.index(target, 0).data(GameRoles::Source).toString();
  const QString appId = source.index(target, 0).data(GameRoles::AppId).toString();
  QSignalSpy updates(&games, &QAbstractItemModel::dataChanged);
  const auto updatedRows = [&updates] {
    QList<int> rows;
    for (const auto& update : std::as_const(updates)) {
      const auto first = update.at(0).toModelIndex().row();
      const auto last = update.at(1).toModelIndex().row();
      for (int row = first; row <= last; ++row) rows.append(row);
    }
    return rows;
  };

  // A metadata change reaches only its own card and does not read every game's key.
  source.reads = 0;
  QVERIFY(metadata.persist(key, {{"rating", 77}}));
  QCOMPARE(updatedRows(), QList<int>{target});
  QVERIFY2(source.reads < 50, qPrintable(QStringLiteral("%1 reads").arg(source.reads)));

  // A source change to one game, such as a finished cover download, is forwarded to its card.
  updates.clear();
  emit source.dataChanged(source.index(target, 0), source.index(target, 0), {GameRoles::CoverPath});
  QCOMPARE(updatedRows(), QList<int>{target});

  // A source status change, which Steam sends after every cover, does not reread the library.
  source.reads = 0;
  emit source.statusChanged();
  QVERIFY2(source.reads < 50, qPrintable(QStringLiteral("%1 reads").arg(source.reads)));

  // The in-game guide finds a running game's card by its source and app id.
  source.reads = 0;
  QCOMPARE(games.rowForGame(gameSource, appId), target);
  QCOMPARE(games.rowForGame(gameSource, QStringLiteral("not-in-library")), -1);
  QCOMPARE(games.rowForGame(QString{}, appId), -1);
  QCOMPARE(source.reads, 0);

  // A linked game's change and lookup both land on the linked card.
  const QString otherAppId = source.index(5, 0).data(GameRoles::AppId).toString();
  QVERIFY(games.linkGames(0, gameSource, QString{}, otherAppId));
  QCOMPARE(games.rowCount(), 1999);
  const int linkedRow = games.rowForGame(gameSource, otherAppId);
  QVERIFY(linkedRow >= 0);
  QCOMPARE(games.rowForGame(gameSource, source.index(0, 0).data(GameRoles::AppId).toString()),
           linkedRow);
  QCOMPARE(games.rowForGame(gameSource, appId), target - 1);
  // A linked game's change used to read every game's key to find its group's card.
  updates.clear();
  source.reads = 0;
  emit source.dataChanged(source.index(5, 0), source.index(5, 0), {GameRoles::CoverPath});
  QCOMPARE(updatedRows(), QList<int>{linkedRow});
  QVERIFY2(source.reads < 50, qPrintable(QStringLiteral("%1 reads").arg(source.reads)));
  updates.clear();
  emit source.dataChanged(source.index(target, 0), source.index(target, 0), {GameRoles::CoverPath});
  QCOMPARE(updatedRows(), QList<int>{target - 1});
}

void CoreTests::metadataUpdatesOnlyInvalidateChangedRoles() {
  class CountingSource : public QIdentityProxyModel {
  public:
    mutable QSet<int> systemReads;
    QVariant data(const QModelIndex& index, int role) const override {
      if (role == GameRoles::System) systemReads.insert(index.row());
      return QIdentityProxyModel::data(index, role);
    }
  } source;
  MockGameModel mock(nullptr, 1500);
  source.setSourceModel(&mock);
  QTemporaryDir temp;
  const auto database = temp.filePath("library.sqlite3");
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  GameMetadata metadata(database, nullptr);
  games.setMetadata(&metadata);
  LibraryFilterModel filter;
  filter.setSourceModel(&games);
  QCOMPARE(filter.rowCount(), 1500);
  const auto key = games.index(10).data(GameRoles::MetadataKey).toString();
  QSignalSpy updates(&games, &QAbstractItemModel::dataChanged);
  QSignalSpy options(&filter, &LibraryFilterModel::metadataOptionsChanged);
  source.systemReads.clear();
  QVariantMap value{{"year", 1994}, {"genres", QStringList{"RPG"}}, {"rating", 91}};
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(updates.size(), 1);
  const auto roles = qvariant_cast<QList<int>>(updates.first()[2]);
  QVERIFY(roles.contains(GameRoles::Year));
  QVERIFY(roles.contains(GameRoles::Genres));
  QVERIFY(roles.contains(GameRoles::Rating));
  QVERIFY(!roles.contains(GameRoles::CoverPath));
  QVERIFY2(source.systemReads.size() <= 1, "Metadata without active filters rescanned the whole library");
  QCOMPARE(options.size(), 1);

  updates.clear(); options.clear();
  value["description"] = "New details without changing library fields";
  QVERIFY(metadata.persist(key, value));
  QVERIFY(updates.isEmpty());
  QVERIFY(options.isEmpty());
  value["rating"] = 92;
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(qvariant_cast<QList<int>>(updates.last()[2]), QList<int>{GameRoles::Rating});
  QVERIFY(options.isEmpty());
  updates.clear();
  value["portrait"] = temp.filePath("new-cover.png");
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(qvariant_cast<QList<int>>(updates.last()[2]), QList<int>{GameRoles::CoverPath});

  updates.clear();
  value["portraitUpdated"] = 12345;
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(qvariant_cast<QList<int>>(updates.last()[2]), QList<int>{GameRoles::CoverPath});

  // Active filters must still respond to metadata and ambiguous identities.
  filter.setGenreFilter("RPG");
  QCOMPARE(filter.rowCount(), 1);
  updates.clear();
  value["identityAmbiguous"] = true;
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(filter.rowCount(), 0);
  const auto ambiguousRoles = qvariant_cast<QList<int>>(updates.last()[2]);
  QVERIFY(ambiguousRoles.contains(GameRoles::Genres));
  QVERIFY(ambiguousRoles.contains(GameRoles::Year));
  value["identityAmbiguous"] = false;
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(filter.rowCount(), 1);
  filter.setDecadeFilter("1990s");
  value["year"] = 2001;
  QVERIFY(metadata.persist(key, value));
  QCOMPARE(filter.rowCount(), 0);
}

void CoreTests::metadataDiscoveryFiltersPersistAndRefresh() {
  QTemporaryDir temp;
  const auto database = temp.filePath("library.sqlite3");
  MockGameModel source(nullptr, 3);
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  GameMetadata metadata(database, nullptr);
  games.setMetadata(&metadata);
  const QString first = games.index(0).data(GameRoles::MetadataKey).toString();
  const QString second = games.index(1).data(GameRoles::MetadataKey).toString();
  QVERIFY(metadata.persist(
      first, {{"igdbId", 1}, {"year", 1994}, {"genres", QStringList{"Adventure", "RPG"}}}));
  QVERIFY(metadata.persist(second,
                           {{"igdbId", 2}, {"year", 2001}, {"genres", QStringList{"Adventure"}}}));
  LibraryFilterModel filter;
  filter.setSourceModel(&games);
  // Background metadata refreshes must not invalidate every visible card.
  QSignalSpy layouts(&filter, &QAbstractItemModel::layoutChanged);
  QSignalSpy resets(&filter, &QAbstractItemModel::modelReset);
  for (int i = 0; i < 12; ++i)
    QVERIFY(metadata.persist(first, {{"igdbId", 1}, {"year", 1994},
                                     {"genres", QStringList{"Adventure", "RPG"}},
                                     {"rating", 80 + i}}));
  QCOMPARE(layouts.count(), 0);
  QCOMPARE(resets.count(), 0);
  filter.setSortMode(LibraryFilterModel::SortMode::Rating);
  QCOMPARE(filter.get(0).value("metadataKey").toString(), first);
  QVERIFY(metadata.persist(second, {{"igdbId", 2}, {"year", 2001},
                                    {"genres", QStringList{"Adventure"}}, {"rating", 99}}));
  QCOMPARE(filter.get(0).value("metadataKey").toString(), second);
  layouts.clear();
  QVERIFY(metadata.persist(second, {{"igdbId", 2}, {"year", 2001},
                                    {"genres", QStringList{"Adventure"}}, {"rating", 99},
                                    {"description", "Background details refresh"}}));
  QCOMPARE(layouts.count(), 0);
  filter.setSortMode(LibraryFilterModel::SortMode::Title);
  QVERIFY(filter.genreNames().contains("RPG"));
  QVERIFY(filter.decadeNames().contains("1990s"));
  QCOMPARE(filter.platformNames(), QStringList{"PC"});
  filter.setGenreFilter("adventure");
  QCOMPARE(filter.rowCount(), 2);
  filter.setDecadeFilter("1990s");
  QCOMPARE(filter.rowCount(), 1);
  filter.setPlatformFilter("PC");
  QCOMPARE(filter.rowCount(), 1);
  QCOMPARE(filter.get(0).value("year").toInt(), 1994);
  const auto savedState = filter.filterState();
  const QString id = filter.saveCurrentFilter("Nineties adventures");
  QVERIFY(!id.isEmpty());
  QSignalSpy options(&filter, &LibraryFilterModel::metadataOptionsChanged);
  QVERIFY(metadata.persist(second,
                           {{"igdbId", 2}, {"year", 1998}, {"genres", QStringList{"Adventure"}}}));
  QCOMPARE(filter.rowCount(), 2);
  QVERIFY(!options.isEmpty());
  QVERIFY(metadata.persist(second, {{"igdbId", 2},
                                    {"year", 1998},
                                    {"genres", QStringList{"Adventure"}},
                                    {"identityAmbiguous", true}}));
  QCOMPARE(filter.rowCount(), 1);
  filter.setPlatformFilter("Super Nintendo");
  QCOMPARE(filter.rowCount(), 0);
  filter.setConsoleFilter("nes");
  QVERIFY(filter.applySavedFilter(id));
  QVERIFY(filter.consoleFilter().isEmpty());
  QCOMPARE(filter.filterState(), savedState);
  QCOMPARE(filter.rowCount(), 1);
  // A legacy query clears new criteria instead of silently inheriting them.
  auto legacy = savedState;
  legacy["version"] = 1;
  for (const auto* key : {"genre", "decade", "platform", "console"})
    legacy.remove(key);
  QVERIFY(games.saveFilter("legacy", "Legacy", legacy));
  QVERIFY(filter.applySavedFilter("legacy"));
  QVERIFY(filter.genreFilter().isEmpty());
  QVERIFY(filter.decadeFilter().isEmpty());
  QVERIFY(filter.platformFilter().isEmpty());
  QCOMPARE(filter.rowCount(), 3);
  // Restart and archive round trips preserve the new criteria.
  UnifiedGameModel reopened(database);
  reopened.addSourceModel(&source);
  reopened.setMetadata(&metadata);
  LibraryFilterModel restored;
  restored.setSourceModel(&reopened);
  QVERIFY(restored.applySavedFilter(id));
  QCOMPARE(restored.filterState(), savedState);
  QCOMPARE(restored.rowCount(), 1);
  BackupPayload payload, read;
  QString error;
  QVERIFY2(BackupSnapshot::capture(database, {}, &payload, &error), qPrintable(error));
  const auto archive = temp.filePath("filters.omakade-backup");
  QVERIFY2(BackupArchive::write(archive, payload, &error), qPrintable(error));
  QVERIFY2(BackupArchive::read(archive, &read, &error), qPrintable(error));
  QCOMPARE(read.library.value("saved_filters"), payload.library.value("saved_filters"));
  auto invalid = savedState;
  invalid["decade"] = "1994";
  QVERIFY(games.saveFilter("invalid", "Invalid", invalid));
  QVERIFY(!filter.applySavedFilter("invalid"));
  const auto stateBefore = filter.filterState();
  filter.setDecadeFilter("1994");
  QCOMPARE(filter.filterState(), stateBefore);
}

void CoreTests::libraryReviewFiltersTrackRepairsAndPersist() {
  QTemporaryDir temp;
  const auto database = temp.filePath("library.sqlite3");
  MockGameModel source(nullptr, 4);
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  GameMetadata metadata(database, nullptr);
  games.setMetadata(&metadata);
  const auto key = [&](int row) { return games.index(row).data(GameRoles::MetadataKey).toString(); };
  QVERIFY(metadata.persist(key(0), {{"igdbId", 1}, {"matchStatus", "Matched to IGDB"}}));
  QVERIFY(metadata.persist(key(1), {{"igdbId", 2}, {"identityAmbiguous", true},
                                    {"matchStatus", "Needs identification: multiple matching editions"}}));
  QVERIFY(metadata.persist(key(2), {{"matchStatus", "Needs identification"}}));
  QVERIFY(metadata.persist(key(3), {{"rejected", true}, {"matchStatus", "Automatic matching disabled"}}));
  LibraryFilterModel filter;
  filter.setSourceModel(&games);
  filter.setReviewFilter("identification");
  QCOMPARE(filter.rowCount(), 2);
  QCOMPARE(filter.get(0).value("appId").toString(), QString("demo-1"));
  const auto saved = filter.filterState();
  const auto id = filter.saveCurrentFilter("Identify these games");
  QVERIFY(!id.isEmpty());
  QSignalSpy resets(&filter, &QAbstractItemModel::modelReset);
  QVERIFY(metadata.persist(key(1), {{"igdbId", 2}, {"matchStatus", "Matched to IGDB"}}));
  QCOMPARE(filter.rowCount(), 1);
  QCOMPARE(filter.get(0).value("appId").toString(), QString("demo-2"));
  QCOMPARE(resets.count(), 0);
  filter.setReviewFilter("artwork");
  QCOMPARE(filter.rowCount(), 4);
  QImage cover(80, 120, QImage::Format_RGB32);
  cover.fill(Qt::red);
  const auto coverPath = temp.filePath("cover.png");
  QVERIFY(cover.save(coverPath));
  QVERIFY(metadata.persist(key(0), {{"igdbId", 1}, {"fallbackCover", coverPath}}));
  QCOMPARE(filter.rowCount(), 3);
  QVERIFY(games.setCustomCover(1, QUrl::fromLocalFile(coverPath)));
  QCOMPARE(filter.rowCount(), 2);
  // An unidentified game with a custom cover still belongs to the combined view.
  QVERIFY(games.setCustomCover(2, QUrl::fromLocalFile(coverPath)));
  QCOMPARE(filter.rowCount(), 1);
  filter.setReviewFilter("either");
  QCOMPARE(filter.rowCount(), 2);
  QVERIFY(metadata.persist(key(2), {{"igdbId", 3}, {"matchStatus", "Matched to IGDB"}}));
  QCOMPARE(filter.rowCount(), 1);
  QVERIFY(games.resetCustomCover(1));
  QCOMPARE(filter.rowCount(), 2);
  QVERIFY(filter.applySavedFilter(id));
  QCOMPARE(filter.rowCount(), 0);
  QCOMPARE(filter.filterState(), saved);
  const auto before = filter.filterState();
  filter.setReviewFilter("unknown");
  QCOMPARE(filter.filterState(), before);
  auto invalid = before;
  invalid["review"] = true;
  QVERIFY(!filter.applyFilterState(invalid));
  auto legacy = before;
  legacy["version"] = 2;
  legacy.remove("review");
  QVERIFY(filter.applyFilterState(legacy));
  QVERIFY(filter.reviewFilter().isEmpty());
  QCOMPARE(filter.rowCount(), 4);
  filter.setReviewFilter("artwork");
  QCOMPARE(filter.revealGame("Demo", "", "demo-0"), 0);
  QVERIFY(filter.reviewFilter().isEmpty());
  UnifiedGameModel reopened(database);
  reopened.addSourceModel(&source);
  reopened.setMetadata(&metadata);
  LibraryFilterModel restored;
  restored.setSourceModel(&reopened);
  QVERIFY(restored.applySavedFilter(id));
  QCOMPARE(restored.filterState(), saved);
  BackupPayload payload, read;
  QString error;
  QVERIFY2(BackupSnapshot::capture(database, {}, &payload, &error), qPrintable(error));
  const auto archive = temp.filePath("review.omakade-backup");
  QVERIFY2(BackupArchive::write(archive, payload, &error), qPrintable(error));
  QVERIFY2(BackupArchive::read(archive, &read, &error), qPrintable(error));
  QCOMPARE(read.library.value("saved_filters"), payload.library.value("saved_filters"));
  metadata.next();
  QVERIFY(!metadata.status().contains("needs identification"));
  QVERIFY(metadata.persist(key(1), {{"igdbId", 2}, {"identityAmbiguous", true},
                                    {"matchStatus", "Needs identification: multiple matching editions"}}));
  metadata.next();
  QVERIFY(metadata.status().contains("1 game needs identification"));
}

void CoreTests::reviewAvailabilityClassifiesMissingPathsAndRuntime() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString singleFolder = temp.filePath(QStringLiteral("games"));
  QVERIFY(QDir().mkpath(singleFolder));
  const QString singleMissing = singleFolder + QStringLiteral("/moved.sfc");
  const QString storageRoot = temp.filePath(QStringLiteral("offline/Games"));
  const QString storageMissingA = storageRoot + QStringLiteral("/one.nes");
  const QString storageMissingB = temp.filePath(QStringLiteral("offline/NES/two.nes"));
  const QString presentPath = singleFolder + QStringLiteral("/present.sfc");
  writeFile(presentPath, QByteArrayLiteral("rom"));

  ReviewAvailability::Entry single;
  single.key = QStringLiteral("manual-one");
  single.source = QStringLiteral("Manual");
  single.path = singleMissing;
  single.manual = true;
  ReviewAvailability::Entry storageA;
  storageA.key = QStringLiteral("rom-one");
  storageA.source = QStringLiteral("RetroArch");
  storageA.path = storageMissingA;
  storageA.emulator = true;
  storageA.route = QStringLiteral("RetroArch");
  storageA.mode = QStringLiteral("Automatic");
  storageA.system = QStringLiteral("nes");
  ReviewAvailability::Entry storageB = storageA;
  storageB.key = QStringLiteral("rom-two");
  storageB.path = storageMissingB;
  ReviewAvailability::Entry runtime = storageA;
  runtime.key = QStringLiteral("runtime");
  runtime.path = presentPath;
  runtime.system = QStringLiteral("snes");
  ReviewAvailability::Entry sourceError;
  sourceError.key = QStringLiteral("source-error");
  sourceError.source = QStringLiteral("Lutris");
  sourceError.installedKnown = true;
  sourceError.installed = true;
  sourceError.sourceError = QStringLiteral("The latest scan was interrupted.");
  const QString manualExecutable = temp.filePath(QStringLiteral("manual-game"));
  writeFile(manualExecutable, QByteArrayLiteral("#!/bin/sh\nexit 0\n"));
  QVERIFY(QFile::setPermissions(manualExecutable, QFile::ReadOwner | QFile::WriteOwner |
                                                     QFile::ExeOwner));
  ReviewAvailability::Entry manualSetup;
  manualSetup.key = QStringLiteral("manual-bad-working-folder");
  manualSetup.source = QStringLiteral("Manual");
  manualSetup.path = manualExecutable;
  manualSetup.manual = true;
  manualSetup.installation = {
      {QStringLiteral("appId"), QStringLiteral("manual-bad-working-folder")},
      {QStringLiteral("launchTarget"), QString::fromUtf8(QJsonDocument(QJsonObject{
          {QStringLiteral("id"), QStringLiteral("manual-bad-working-folder")},
          {QStringLiteral("executable"), manualExecutable},
          {QStringLiteral("directory"), temp.filePath(QStringLiteral("missing-folder"))},
          {QStringLiteral("arguments"), QJsonArray{}}}).toJson(QJsonDocument::Compact))}};

  int planChecks = 0;
  const auto results = ReviewAvailability::evaluate(
      {single, storageA, storageB, runtime, sourceError, manualSetup},
      [](const QString& path) { return GameLauncher::contentAvailable(path); },
      ReviewAvailability::firstMissingAncestor,
      [&planChecks](const ReviewAvailability::Entry&) {
        ++planChecks;
        return ReviewAvailability::Plan{QStringLiteral("RetroArch is not installed."),
                                        QStringLiteral("runtime")};
      });
  QCOMPARE(results.size(), 6);
  QCOMPARE(results.at(0).reasons, QStringList{QStringLiteral("missing-file")});
  QCOMPARE(results.at(0).reasonDetails.first().toMap().value(QStringLiteral("detail")).toString(),
           singleMissing);
  QCOMPARE(results.at(1).reasons, QStringList{QStringLiteral("missing-storage")});
  QCOMPARE(results.at(1).reasonDetails.first().toMap().value(QStringLiteral("detail")).toString(),
           temp.filePath(QStringLiteral("offline")));
  QCOMPARE(results.at(2).reasons, QStringList{QStringLiteral("missing-storage")});
  QCOMPARE(results.at(3).reasons, QStringList{QStringLiteral("runtime")});
  QCOMPARE(results.at(3).reasonDetails.first().toMap().value(QStringLiteral("detail")).toString(),
           QStringLiteral("RetroArch is not installed."));
  QCOMPARE(results.at(4).reasons, QStringList{QStringLiteral("source-error")});
  QCOMPARE(results.at(4).reasonDetails.first().toMap().value(QStringLiteral("label")).toString(),
           QStringLiteral("Lutris scan failed"));
  QCOMPARE(results.at(5).reasons, QStringList{QStringLiteral("runtime")});
  QVERIFY(results.at(5).reasonDetails.first().toMap().value(QStringLiteral("detail")).toString()
              .contains(QStringLiteral("working folder")));
  QVERIFY(!results.at(5).contentAvailable);
  QCOMPARE(planChecks, 1);
}

void CoreTests::reviewUnavailableFilterRemainsAnUmbrella() {
  QVERIFY(ReviewAvailability::matchesFilter(QStringLiteral("unavailable"),
                                             {QStringLiteral("missing-file")}));
  QVERIFY(ReviewAvailability::matchesFilter(QStringLiteral("unavailable"),
                                             {QStringLiteral("missing-storage")}));
  QVERIFY(ReviewAvailability::matchesFilter(QStringLiteral("unavailable"),
                                             {QStringLiteral("runtime")}));
  QVERIFY(ReviewAvailability::matchesFilter(QStringLiteral("unavailable"),
                                             {QStringLiteral("source-error")}));
  QVERIFY(!ReviewAvailability::matchesFilter(QStringLiteral("unavailable"),
                                              {QStringLiteral("artwork")}));

  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  QStandardItemModel source(1, 1);
  auto* item = new QStandardItem(QStringLiteral("Moved game"));
  item->setData(QStringLiteral("Other"), GameRoles::Source);
  item->setData(QStringLiteral("moved-game"), GameRoles::AppId);
  item->setData(QStringLiteral("fixture://cover"), GameRoles::CoverPath);
  item->setData(temp.filePath(QStringLiteral("offline/Games/moved.sfc")), GameRoles::InstallPath);
  item->setData(false, GameRoles::Installed);
  source.setItem(0, 0, item);
  UnifiedGameModel games(temp.filePath(QStringLiteral("library.sqlite3")));
  games.addSourceModel(&source);
  LibraryFilterModel filter;
  filter.setSourceModel(&games);
  filter.setAvailability(LibraryFilterModel::Availability::AllGames);
  filter.setReviewFilter(QStringLiteral("unavailable"));
  QVERIFY(!games.reviewReasons(0).contains(QStringLiteral("missing-file")));
  QCOMPARE(filter.rowCount(), 0);
  QTRY_COMPARE_WITH_TIMEOUT(filter.rowCount(), 1, 4000);
  QVERIFY(games.reviewReasons(0).contains(QStringLiteral("missing-file")));
  QVERIFY(SavedFilterRules::valid(QJsonObject::fromVariantMap(filter.filterState())));
  QCOMPARE(games.data(games.index(0), GameRoles::Installed).toBool(), false);
  filter.setReviewFilter(QStringLiteral("missing-file"));
  QCOMPARE(filter.rowCount(), 1);
  filter.setReviewFilter(QStringLiteral("runtime"));
  QCOMPARE(filter.rowCount(), 0);
  filter.setReviewFilter(QStringLiteral("unavailable"));

  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();
  games.recheckAvailability({key});
  QCOMPARE(filter.rowCount(), 0);
  QTRY_COMPARE_WITH_TIMEOUT(filter.rowCount(), 1, 4000);
}

void CoreTests::reviewAvailabilityRunsAsynchronouslyAndScalesToTenThousand() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString path = temp.filePath(QStringLiteral("game.sfc"));
  const QString missingPath = temp.filePath(QStringLiteral("offline/Games/missing.sfc"));
  writeFile(path, QByteArrayLiteral("rom"));
  QVector<ReviewAvailability::Entry> entries;
  entries.reserve(10000);
  for (int index = 0; index < 10000; ++index) {
    ReviewAvailability::Entry entry;
    entry.key = QStringLiteral("game-%1").arg(index);
    entry.source = QStringLiteral("RetroArch");
    entry.path = index == 9999 ? missingPath : path;
    entry.route = QStringLiteral("RetroArch");
    entry.mode = QStringLiteral("Automatic");
    entry.system = QStringLiteral("snes");
    entry.emulator = true;
    entries.append(std::move(entry));
  }
  const std::thread::id uiThread = std::this_thread::get_id();
  std::thread::id statThread;
  std::thread::id ancestorThread;
  std::atomic_int statCalls{0};
  std::atomic_int planCalls{0};
  ReviewAvailability::Evaluation evaluation;
  std::thread worker([&] {
    QElapsedTimer timer;
    timer.start();
    const auto evaluated = ReviewAvailability::evaluate(
        entries,
        [&statThread, &statCalls](const QString& file) {
          statThread = std::this_thread::get_id();
          ++statCalls;
          return QFileInfo(file).isFile();
        },
        [&ancestorThread](const QString& missing) {
          ancestorThread = std::this_thread::get_id();
          return ReviewAvailability::firstMissingAncestor(missing);
        },
        [&planCalls](const ReviewAvailability::Entry&) {
          ++planCalls;
          return ReviewAvailability::Plan{};
        });
    evaluation = {evaluated, timer.elapsed(), static_cast<int>(entries.size())};
  });
  worker.join();
  QCOMPARE(evaluation.entryCount, 10000);
  QCOMPARE(evaluation.results.size(), 10000);
  QCOMPARE(statCalls.load(), 10000);
  QCOMPARE(planCalls.load(), 1);
  QVERIFY(statThread != uiThread);
  QVERIFY(ancestorThread != uiThread);
  QVERIFY(evaluation.results.last().reasons.contains(QStringLiteral("missing-file")));
  qInfo() << "Review availability evaluator checked" << evaluation.entryCount << "paths in"
          << evaluation.elapsedMs << "ms on a worker thread";

  MockGameModel largeSource(nullptr, 10000);
  UnifiedGameModel largeLibrary(temp.filePath(QStringLiteral("large-library.sqlite3")));
  largeLibrary.addSourceModel(&largeSource);
  QTRY_COMPARE_WITH_TIMEOUT(largeLibrary.lastReviewAvailabilityEntryCount(), 10000, 10000);
  qInfo() << "UnifiedGameModel worker evaluated" << largeLibrary.lastReviewAvailabilityEntryCount()
          << "games in" << largeLibrary.lastReviewAvailabilityElapsedMs() << "ms";
}

void CoreTests::reviewAvailabilityPreservesSupersededWork() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  QStandardItemModel source(2, 1);
  for (int row = 0; row < 2; ++row) {
    auto* item = new QStandardItem(QStringLiteral("Missing %1").arg(row));
    item->setData(QStringLiteral("Other"), GameRoles::Source);
    item->setData(QString::number(row), GameRoles::AppId);
    item->setData(temp.filePath(QStringLiteral("missing-%1.sfc").arg(row)), GameRoles::InstallPath);
    item->setData(false, GameRoles::Installed);
    source.setItem(row, 0, item);
  }
  auto* pool = QThreadPool::globalInstance();
  pool->waitForDone();
  const int previousMaximum = pool->maxThreadCount();
  pool->setMaxThreadCount(1);
  const auto restorePool = qScopeGuard([&] { pool->setMaxThreadCount(previousMaximum); });
  UnifiedGameModel games(temp.filePath(QStringLiteral("library.sqlite3")));
  games.addSourceModel(&source);
  const QString first = games.data(games.index(0), GameRoles::MetadataKey).toString();
  const QString second = games.data(games.index(1), GameRoles::MetadataKey).toString();
  QSemaphore entered, resume;
  auto blocker = QtConcurrent::run(pool, [&] { entered.release(); resume.acquire(); });
  const auto unblock = qScopeGuard([&] { resume.release(); blocker.waitForFinished(); });
  QVERIFY(entered.tryAcquire(1, 2000));
  QVERIFY(QMetaObject::invokeMethod(&games, "startReviewAvailability", Qt::DirectConnection));
  games.recheckAvailability({first});
  resume.release();
  blocker.waitForFinished();
  QTRY_VERIFY_WITH_TIMEOUT(games.reviewReasons(0).contains(QStringLiteral("missing-file")), 4000);
  QTRY_VERIFY_WITH_TIMEOUT(games.reviewReasons(1).contains(QStringLiteral("missing-file")), 4000);

  blocker = QtConcurrent::run(pool, [&] { entered.release(); resume.acquire(); });
  QVERIFY(entered.tryAcquire(1, 2000));
  games.recheckAvailability({first});
  QVERIFY(QMetaObject::invokeMethod(&games, "startReviewAvailability", Qt::DirectConnection));
  games.recheckAvailability({second});
  resume.release();
  blocker.waitForFinished();
  QTRY_VERIFY_WITH_TIMEOUT(games.reviewReasons(0).contains(QStringLiteral("missing-file")), 4000);
  QTRY_VERIFY_WITH_TIMEOUT(games.reviewReasons(1).contains(QStringLiteral("missing-file")), 4000);
}

void CoreTests::repairReviewPositionMovesToTheSameIndex() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString database = temp.filePath(QStringLiteral("library.sqlite3"));
  MockGameModel source(nullptr, 3, false, true);
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  GameMetadata metadata(database, nullptr);
  games.setMetadata(&metadata);
  LibraryRepair repair(&games, &metadata, temp.filePath(QStringLiteral("review.ini")));
  repair.setReason(QStringLiteral("identification"));
  QTRY_COMPARE_WITH_TIMEOUT(repair.entries().size(), 3, 3000);
  const QString first = games.data(games.index(0), GameRoles::MetadataKey).toString();
  const QString second = games.data(games.index(1), GameRoles::MetadataKey).toString();
  const QString third = games.data(games.index(2), GameRoles::MetadataKey).toString();
  QCOMPARE(repair.current().value(QStringLiteral("metadataKey")).toString(), first);

  repair.move(1);
  QCOMPARE(repair.current().value(QStringLiteral("metadataKey")).toString(), second);
  QVERIFY(metadata.persist(second, {{QStringLiteral("igdbId"), 2},
                                    {QStringLiteral("matchStatus"), QStringLiteral("Matched to IGDB")}}));
  QTRY_COMPARE_WITH_TIMEOUT(repair.entries().size(), 2, 3000);
  QCOMPARE(repair.current().value(QStringLiteral("metadataKey")).toString(), third);

  QVERIFY(metadata.persist(third, {{QStringLiteral("igdbId"), 3},
                                  {QStringLiteral("matchStatus"), QStringLiteral("Matched to IGDB")}}));
  QTRY_COMPARE_WITH_TIMEOUT(repair.entries().size(), 1, 3000);
  QCOMPARE(repair.current().value(QStringLiteral("metadataKey")).toString(), first);

  QVERIFY(metadata.persist(first, {{QStringLiteral("igdbId"), 1},
                                  {QStringLiteral("matchStatus"), QStringLiteral("Matched to IGDB")}}));
  QTRY_VERIFY_WITH_TIMEOUT(repair.entries().isEmpty(), 3000);
  QVERIFY(repair.current().value(QStringLiteral("metadataKey")).toString().isEmpty());
  QCOMPARE(repair.message(), QStringLiteral("Nothing left to review in these filters"));
}

void CoreTests::libraryRepairRelocationPreviewRefusals() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString oldPath = temp.filePath(QStringLiteral("roms/missing.sfc"));
  const QString duplicatePath = temp.filePath(QStringLiteral("roms/already.sfc"));
  const QString validPath = temp.filePath(QStringLiteral("roms/new.sfc"));
  const QString wrongTypePath = temp.filePath(QStringLiteral("roms/new.nes"));
  const QString directoryPath = temp.filePath(QStringLiteral("roms/folder"));
  writeFile(duplicatePath, QByteArrayLiteral("duplicate"));
  writeFile(validPath, QByteArrayLiteral("new rom"));
  writeFile(wrongTypePath, QByteArrayLiteral("wrong console"));
  QVERIFY(QDir().mkpath(directoryPath));
  QStandardItemModel source(4, 1);
  const auto addGame = [&source](int row, const QString& title, const QString& system,
                                 const QString& sourceName, const QString& appId,
                                 const QString& path) {
    auto* item = new QStandardItem(title);
    item->setData(title, GameRoles::Title);
    item->setData(sourceName, GameRoles::Source);
    item->setData(appId, GameRoles::AppId);
    item->setData(system, GameRoles::System);
    item->setData(path, GameRoles::InstallPath);
    item->setData(true, GameRoles::Installed);
    item->setData(QStringLiteral("fixture://cover"), GameRoles::CoverPath);
    source.setItem(row, 0, item);
  };
  addGame(0, QStringLiteral("Missing Cartridge"), QStringLiteral("snes"),
          QStringLiteral("RetroArch"), QStringLiteral("missing"), oldPath);
  addGame(1, QStringLiteral("Existing Cartridge"), QStringLiteral("snes"),
          QStringLiteral("RetroArch"), QStringLiteral("existing"), duplicatePath);
  addGame(2, QStringLiteral("Manual Game"), QStringLiteral("snes"), QStringLiteral("Manual"),
          QStringLiteral("manual"), oldPath);
  addGame(3, QStringLiteral("Steam Game"), QStringLiteral("snes"), QStringLiteral("Steam"),
          QStringLiteral("123"), oldPath);

  UnifiedGameModel games(temp.filePath(QStringLiteral("library.sqlite3")));
  games.addSourceModel(&source);
  GameMetadata metadata(temp.filePath(QStringLiteral("library.sqlite3")), nullptr);
  games.setMetadata(&metadata);
  GameLauncher launcher;
  launcher.setSetupDatabase(temp.filePath(QStringLiteral("launch.sqlite3")));
  games.setLaunchSetupResolver([&launcher](const QVariantMap& installation) {
    return launcher.setupOverride(installation);
  });
  games.setLaunchSetups(launcher.setupOverrides());
  QObject::connect(&launcher, &GameLauncher::setupChanged, &games, [&] {
    games.setLaunchSetups(launcher.setupOverrides());
  });
  SaveBackups backups(temp.path(), temp.filePath(QStringLiteral("retroarch.cfg")),
                      temp.filePath(QStringLiteral("backups")), [] { return false; });
  LibraryRepair repair(&games, &metadata, temp.filePath(QStringLiteral("review.ini")));
  repair.setLauncher(&launcher);
  repair.setSaveBackups(&backups);
  QStringList keys(4);
  for (int row = 0; row < games.rowCount(); ++row) {
    const QString id = games.data(games.index(row), GameRoles::AppId).toString();
    if (id == QStringLiteral("missing"))
      keys[0] = games.data(games.index(row), GameRoles::MetadataKey).toString();
    else if (id == QStringLiteral("existing"))
      keys[1] = games.data(games.index(row), GameRoles::MetadataKey).toString();
    else if (id == QStringLiteral("manual"))
      keys[2] = games.data(games.index(row), GameRoles::MetadataKey).toString();
    else if (id == QStringLiteral("123"))
      keys[3] = games.data(games.index(row), GameRoles::MetadataKey).toString();
  }
  QVERIFY(!keys.contains(QString{}));
  QCOMPARE(repair.previewRelocation(keys.at(0), QStringLiteral("relative.sfc"))
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("Choose an existing absolute game file."));
  QCOMPARE(repair.previewRelocation(keys.at(0), temp.filePath(QStringLiteral("absent.sfc")))
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("Choose an existing absolute game file."));
  QCOMPARE(repair.previewRelocation(keys.at(0), directoryPath)
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("Choose a game file, not a folder."));
  QCOMPARE(repair.previewRelocation(keys.at(0), wrongTypePath)
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("Choose a file for this game's console."));
  QCOMPARE(repair.previewRelocation(keys.at(0), duplicatePath)
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("Already in your library as “Existing Cartridge”. Link them from Manage instead."));
  const QString duplicateAlias = temp.filePath(QStringLiteral("roms/linked.sfc"));
  QVERIFY(QFile::link(duplicatePath, duplicateAlias));
  QCOMPARE(repair.previewRelocation(keys.at(0), duplicateAlias)
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("Already in your library as “Existing Cartridge”. Link them from Manage instead."));
  QCOMPARE(repair.previewRelocation(keys.at(1), duplicateAlias)
               .value(QStringLiteral("refusal")).toString(),
           QStringLiteral("This game already uses that file."));
  QVERIFY(repair.previewRelocation(keys.at(0), validPath).value(QStringLiteral("ok")).toBool());
  const QString hashPath = temp.filePath(QStringLiteral("roms/#Hacks/Game #2.sfc"));
  writeFile(hashPath, QByteArrayLiteral("patched rom"));
  QVERIFY(repair.previewRelocation(keys.at(0), hashPath).value(QStringLiteral("ok")).toBool());
  const QString hashAlias = temp.filePath(QStringLiteral("roms/Game #3.sfc"));
  QVERIFY(QFile::link(duplicatePath, hashAlias));
  QVERIFY(repair.previewRelocation(keys.at(0), hashAlias)
              .value(QStringLiteral("refusal")).toString().contains(QStringLiteral("Already in your library")));
  QVERIFY(repair.previewRelocation(keys.at(2), validPath)
              .value(QStringLiteral("refusal")).toString().contains(QStringLiteral("Only emulator")));
  QVERIFY(repair.previewRelocation(keys.at(3), validPath)
              .value(QStringLiteral("refusal")).toString().contains(QStringLiteral("Only emulator")));
}

void CoreTests::libraryRepairRelocationUndoPersistsAndPreservesIndependentRepairs() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString home = temp.path();
  const QString oldPath = temp.filePath(QStringLiteral("roms/Old.sfc"));
  const QString firstPath = temp.filePath(QStringLiteral("roms/New.sfc"));
  const QString core = temp.filePath(QStringLiteral("snes9x_libretro.so"));
  const QString saveFolder = temp.filePath(QStringLiteral("saves/Snes9x"));
  const QString oldSave = saveFolder + QStringLiteral("/Old.srm");
  const QString firstSave = saveFolder + QStringLiteral("/New.srm");
  const QString config = temp.filePath(QStringLiteral("retroarch.cfg"));
  writeFile(oldPath, QByteArrayLiteral("old rom"));
  writeFile(firstPath, QByteArrayLiteral("new rom"));
  writeFile(core, QByteArrayLiteral("core"));
  writeFile(oldSave, QByteArrayLiteral("old save"));
  writeFile(firstSave, QByteArrayLiteral("first current save"));
  GameLauncher launcher;
  launcher.setSetupDatabase(temp.filePath(QStringLiteral("launch.sqlite3")));
  const QVariantMap installation{{QStringLiteral("source"), QStringLiteral("RetroArch")},
                                 {QStringLiteral("system"), QStringLiteral("snes")},
                                 {QStringLiteral("appId"), QStringLiteral("relocation-game")},
                                 {QStringLiteral("installPath"), oldPath},
                                 {QStringLiteral("launchTarget"), core}};
  QVERIFY(launcher.saveSetup(installation, QStringLiteral("Automatic"), core, false, oldPath));
  writeFile(config,
            QByteArrayLiteral("savefile_directory = \"~/saves\"\n"
                              "savefiles_in_content_dir = \"false\"\n"
                              "sort_savefiles_enable = \"true\"\n"
                              "sort_savefiles_by_content_enable = \"false\"\n"
                              "auto_overrides_enable = \"false\"\n"));
  SaveBackups backups(home, config, temp.filePath(QStringLiteral("backups")), [] { return false; });
  QVERIFY(backups.protect(oldPath, core));
  backups.selectLaunch(QStringLiteral("RetroArch"), oldPath, core, false,
                       QStringLiteral("relocation-game"), {}, {});
  QVERIFY(backups.snapshotSelected());
  QVERIFY(QFile::remove(oldPath));

  QStandardItemModel source(1, 1);
  auto* item = new QStandardItem(QStringLiteral("Relocation Game"));
  item->setData(QStringLiteral("RetroArch"), GameRoles::Source);
  item->setData(QStringLiteral("relocation-game"), GameRoles::AppId);
  item->setData(QStringLiteral("snes"), GameRoles::System);
  item->setData(oldPath, GameRoles::InstallPath);
  item->setData(core, GameRoles::LaunchTarget);
  item->setData(QStringLiteral("fixture://cover"), GameRoles::CoverPath);
  item->setData(true, GameRoles::Installed);
  source.setItem(0, 0, item);
  const QString database = temp.filePath(QStringLiteral("library.sqlite3"));
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  GameMetadata metadata(database, nullptr);
  games.setMetadata(&metadata);
  launcher.setSaveBackups(&backups);
  games.setLaunchInspector([&launcher](const QVariantMap& game) { return launcher.inspect(game); });
  games.setLaunchSetupResolver([&launcher](const QVariantMap& installation) {
    return launcher.setupOverride(installation);
  });
  games.setLaunchSetups(launcher.setupOverrides());
  QObject::connect(&launcher, &GameLauncher::setupChanged, &games, [&] {
    games.setLaunchSetups(launcher.setupOverrides());
  });
  const QString statePath = temp.filePath(QStringLiteral("review.ini"));
  LibraryRepair repair(&games, &metadata, statePath);
  repair.setLauncher(&launcher);
  repair.setSaveBackups(&backups);
  repair.setReason(QStringLiteral("missing-file"));
  QTRY_COMPARE_WITH_TIMEOUT(repair.entries().size(), 1, 4000);
  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();
  QCOMPARE(repair.current().value(QStringLiteral("metadataKey")).toString(), key);
  QVERIFY(repair.checkpoint(QStringLiteral("identity")));
  QVERIFY(metadata.persist(key, {{QStringLiteral("igdbId"), 123},
                                 {QStringLiteral("matchStatus"), QStringLiteral("Matched to IGDB")}}));
  const QVariantMap relocationPreview = repair.previewRelocation(key, firstPath);
  QVERIFY(relocationPreview.value(QStringLiteral("ok")).toBool());
  QCOMPARE(relocationPreview.value(QStringLiteral("backupMessages")).toStringList().first(),
           QStringLiteral("Save backups are copied to the new location; the originals stay where they are."));
  QVERIFY(repair.relocate(key, firstPath));
  QCOMPARE(launcher.setupOverride(games.reviewGame(0)).value(QStringLiteral("path")).toString(),
           firstPath);
  QCOMPARE(backups.count(firstPath), 2);
  const auto backupTreeHashes = [](const QString& root) {
    QMap<QString, QByteArray> hashes;
    QDirIterator files(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
      const QString filePath = files.next();
      QFile file(filePath);
      if (file.open(QIODevice::ReadOnly))
        hashes.insert(QDir(root).relativeFilePath(filePath),
                      QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256));
    }
    return hashes;
  };
  const QString relocatedKey = QString::fromLatin1(
      QCryptographicHash::hash(firstPath.toUtf8(), QCryptographicHash::Sha256).toHex());
  const QString relocatedLegacyRoot = temp.filePath(QStringLiteral("backups/")) + relocatedKey;
  const QString relocatedSetRoot = temp.filePath(QStringLiteral("backups/sets/")) + relocatedKey;
  const auto relocatedLegacyHashes = backupTreeHashes(relocatedLegacyRoot);
  const auto relocatedSetHashes = backupTreeHashes(relocatedSetRoot);
  QVERIFY(repair.undo(QStringLiteral("identity")));
  QCOMPARE(launcher.setupOverride(games.reviewGame(0)).value(QStringLiteral("path")).toString(),
           firstPath);
  QVERIFY(metadata.entry(key).value(QStringLiteral("igdbId")).isNull());

  {
    LibraryRepair reopened(&games, &metadata, statePath);
    reopened.setLauncher(&launcher);
    reopened.setSaveBackups(&backups);
    QVERIFY(reopened.hasRelocation(key));
    QVERIFY(reopened.undoRelocation(key));
    QVERIFY(!reopened.hasRelocation(key));
    QCOMPARE(launcher.setupOverride(games.reviewGame(0)).value(QStringLiteral("path")).toString(),
             oldPath);
    QCOMPARE(backups.count(oldPath), 2);
    QCOMPARE(backups.count(firstPath), 2);
    QCOMPARE(metadata.entry(key).value(QStringLiteral("igdbId")).isNull(), true);
    const QVariantMap retryPreview = reopened.previewRelocation(key, firstPath);
    QVERIFY(retryPreview.value(QStringLiteral("ok")).toBool());
    QVERIFY(retryPreview.value(QStringLiteral("backupMessages")).toStringList().contains(
        QStringLiteral("Earlier copied save backups will be used.")));
    QVERIFY(reopened.relocate(key, firstPath));
    QCOMPARE(launcher.setupOverride(games.reviewGame(0)).value(QStringLiteral("path")).toString(),
             firstPath);
    QCOMPARE(backups.count(firstPath), 2);
    QCOMPARE(backupTreeHashes(relocatedLegacyRoot), relocatedLegacyHashes);
    QCOMPARE(backupTreeHashes(relocatedSetRoot), relocatedSetHashes);
    QVERIFY(reopened.undoRelocation(key));
    QCOMPARE(launcher.setupOverride(games.reviewGame(0)).value(QStringLiteral("path")).toString(),
             oldPath);
    QCOMPARE(backups.count(firstPath), 2);
    QCOMPARE(backupTreeHashes(relocatedLegacyRoot), relocatedLegacyHashes);
    QCOMPARE(backupTreeHashes(relocatedSetRoot), relocatedSetHashes);
    backups.selectLaunch(QStringLiteral("RetroArch"), oldPath, core, false,
                         QStringLiteral("relocation-game"), {}, {});
    writeFile(oldSave, QByteArrayLiteral("new backup after undo"));
    QVERIFY(backups.snapshotSelected());
    const QVariantMap changedSource = reopened.previewRelocation(key, firstPath);
    QVERIFY(!changedSource.value(QStringLiteral("ok")).toBool());
    QCOMPARE(changedSource.value(QStringLiteral("refusal")).toString(),
             QStringLiteral("Save backups at the previous location changed. Review them before relocating again."));
    backups.selectLaunch(QStringLiteral("RetroArch"), firstPath, core, false,
                         QStringLiteral("relocation-game"), {}, {});
    writeFile(firstSave, QByteArrayLiteral("post-relocation save"));
    QVERIFY(backups.snapshotSelected());
    const QVariantMap destinationConflict = reopened.previewRelocation(key, firstPath);
    QVERIFY(!destinationConflict.value(QStringLiteral("ok")).toBool());
    QCOMPARE(destinationConflict.value(QStringLiteral("refusal")).toString(),
             QStringLiteral("Save backups already exist at the new location."));
    QVERIFY(!reopened.relocate(key, firstPath));
    QCOMPARE(launcher.setupOverride(games.reviewGame(0)).value(QStringLiteral("path")).toString(),
             oldPath);
  }
}

void CoreTests::libraryRepairRelocationSetupFailureRollsBackBackupCopy() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QString oldPath = temp.filePath(QStringLiteral("roms/Old.sfc"));
  const QString newPath = temp.filePath(QStringLiteral("roms/New.sfc"));
  const QString core = temp.filePath(QStringLiteral("snes9x_libretro.so"));
  const QString save = temp.filePath(QStringLiteral("saves/Snes9x/Old.srm"));
  const QString newSave = temp.filePath(QStringLiteral("saves/Snes9x/New.srm"));
  const QString config = temp.filePath(QStringLiteral("retroarch.cfg"));
  writeFile(oldPath, QByteArrayLiteral("old rom"));
  writeFile(newPath, QByteArrayLiteral("new rom"));
  writeFile(core, QByteArrayLiteral("core"));
  writeFile(save, QByteArrayLiteral("old save"));
  writeFile(newSave, QByteArrayLiteral("new save"));
  writeFile(config,
            QByteArrayLiteral("savefile_directory = \"~/saves\"\n"
                              "savefiles_in_content_dir = \"false\"\n"
                              "sort_savefiles_enable = \"true\"\n"
                              "sort_savefiles_by_content_enable = \"false\"\n"
                              "auto_overrides_enable = \"false\"\n"));
  SaveBackups backups(temp.path(), config, temp.filePath(QStringLiteral("backups")), [] { return false; });
  QVERIFY(backups.protect(oldPath, core));
  backups.selectLaunch(QStringLiteral("RetroArch"), oldPath, core, false,
                       QStringLiteral("relocation-game"), {}, {});
  QVERIFY(backups.snapshotSelected());
  SaveSetStore sharedStore(temp.filePath(QStringLiteral("backups/sets")), [] { return false; });
  SaveLayout sharedLayout{{save}, {}, QStringLiteral("Shared fixture saves"), {}, true};
  const QJsonObject sharedContext{{QStringLiteral("source"), QStringLiteral("RetroArch")},
                                  {QStringLiteral("game"), oldPath},
                                  {QStringLiteral("core"), core}};
  QString sharedError;
  QVERIFY2(sharedStore.snapshot(oldPath, sharedContext, sharedLayout, &sharedError),
           qPrintable(sharedError));
  const int oldBackupCount = backups.count(oldPath);
  QVERIFY(oldBackupCount >= 3);
  QVERIFY(QFile::remove(oldPath));

  QStandardItemModel source(1, 1);
  auto* item = new QStandardItem(QStringLiteral("Relocation Game"));
  item->setData(QStringLiteral("RetroArch"), GameRoles::Source);
  item->setData(QStringLiteral("relocation-game"), GameRoles::AppId);
  item->setData(QStringLiteral("snes"), GameRoles::System);
  item->setData(oldPath, GameRoles::InstallPath);
  item->setData(core, GameRoles::LaunchTarget);
  item->setData(true, GameRoles::Installed);
  source.setItem(0, 0, item);
  UnifiedGameModel games(temp.filePath(QStringLiteral("library.sqlite3")));
  games.addSourceModel(&source);
  GameLauncher launcher;
  const QString blocker = temp.filePath(QStringLiteral("database-blocker"));
  writeFile(blocker, QByteArrayLiteral("not a directory"));
  launcher.setSetupDatabase(blocker + QStringLiteral("/launch.sqlite3"));
  games.setLaunchSetupResolver([&launcher](const QVariantMap& installation) {
    return launcher.setupOverride(installation);
  });
  games.setLaunchSetups(launcher.setupOverrides());
  QObject::connect(&launcher, &GameLauncher::setupChanged, &games, [&] {
    games.setLaunchSetups(launcher.setupOverrides());
  });
  LibraryRepair repair(&games, nullptr, temp.filePath(QStringLiteral("review.ini")));
  repair.setLauncher(&launcher);
  repair.setSaveBackups(&backups);
  repair.setReason(QStringLiteral("missing-file"));
  QTRY_COMPARE_WITH_TIMEOUT(repair.entries().size(), 1, 4000);
  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();
  QVERIFY(repair.previewRelocation(key, newPath).value(QStringLiteral("ok")).toBool());
  QVERIFY(!repair.relocate(key, newPath));
  QVERIFY(!repair.hasRelocation(key));
  QCOMPARE(backups.count(oldPath), oldBackupCount);
  QCOMPARE(backups.count(newPath), 0);
  QVERIFY(repair.previewRelocation(key, newPath).value(QStringLiteral("ok")).toBool());
  const QString hashed = QString::fromLatin1(
      QCryptographicHash::hash(newPath.toUtf8(), QCryptographicHash::Sha256).toHex());
  QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("backups/")) + hashed));
  QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("backups/sets/")) + hashed));
}

void CoreTests::homeDiscoveryRespectsLibraryState() {
  QTemporaryDir temp;
  const QString path = temp.filePath("home.sqlite3");
  MockGameModel source(nullptr, 24);
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  HomeModel home(&games, path);
  QVERIFY(games.setCompletionStatus(10, "backlog"));
  QVERIFY(games.setCompletionStatus(11, "completed"));
  QVERIFY(games.setCompletionStatus(12, "abandoned"));
  QVERIFY(games.bulkOrganize({games.index(13).data(GameRoles::MetadataKey).toString()}, {{"hidden", true}}));
  QVERIFY(games.createCollection("Weekend"));
  QVERIFY(games.setCollectionMembership(10, "Weekend", true));
  home.setActive(true);
  QCOMPARE(home.gameCount(), 23);
  QCOMPARE(home.suggestions().first().toMap().value("appId").toString(), QString("demo-10"));
  QCOMPARE(home.suggestions().first().toMap().value("suggestionReason").toString(), QString("From your backlog"));
  bool collectionFound = false;
  for (const auto& item : home.shortcuts()) {
    const auto shortcut = item.toMap();
    if (shortcut.value("kind") == "collection" && shortcut.value("value") == "Weekend") {
      collectionFound = true;
      QCOMPARE(shortcut.value("count").toInt(), 1);
    }
  }
  QVERIFY(collectionFound);
  QVERIFY(home.enqueue("Demo", "", "demo-10"));
  QSet<QString> excluded{"demo-10", "demo-11", "demo-12", "demo-13"};
  for (const auto& item : home.recent()) excluded.insert(item.toMap().value("appId").toString());
  QSet<QString> seen;
  for (const auto& item : home.suggestions()) {
    const auto game = item.toMap();
    const auto id = game.value("appId").toString();
    QVERIFY(!excluded.contains(id));
    QVERIFY(!seen.contains(id));
    QVERIFY(!game.value("suggestionReason").toString().isEmpty());
    seen.insert(id);
  }
  const auto before = home.suggestions();
  home.refresh();
  QCOMPARE(home.suggestions(), before);
  games.setSourceEnabled("Demo", false);
  home.refresh();
  QVERIFY(home.suggestions().isEmpty());
  QVERIFY(home.shortcuts().isEmpty());
  QCOMPARE(home.gameCount(), 0);
}

void CoreTests::homeRefreshOnlyReadsChangedGames() {
  // Count expensive artwork reads, not wall time: a single update in a real-sized
  // library must not trigger another full-library scan on the GUI thread.
  class CountingSource : public QIdentityProxyModel {
  public:
    mutable QSet<int> artworkRows;
    QVariant data(const QModelIndex& index, int role) const override {
      if (role == GameRoles::CoverPath) artworkRows.insert(index.row());
      return QIdentityProxyModel::data(index, role);
    }
  } source;
  MockGameModel mock(nullptr, 1500);
  source.setSourceModel(&mock);
  QTemporaryDir temp;
  UnifiedGameModel games(temp.filePath("home.sqlite3"));
  games.addSourceModel(&source);
  games.setCompletionStatus(10, "backlog");
  HomeModel home(&games, {});
  home.setActive(true);
  QCoreApplication::processEvents();
  // Opening Home only materializes display/artwork roles for shelf entries, not all 1,500 games.
  QVERIFY(!source.artworkRows.isEmpty());
  QVERIFY(source.artworkRows.size() < 50);
  const bool favorite = home.suggestions().first().toMap().value("favorite").toBool();
  source.artworkRows.clear();
  QSignalSpy changed(&home, &HomeModel::changed);
  mock.toggleFavorite(10);
  QTRY_VERIFY(!changed.isEmpty());
  QCOMPARE(source.artworkRows, QSet<int>{10});
  QCOMPARE(home.suggestions().first().toMap().value("favorite").toBool(), !favorite);

  // Updating an off-shelf game should not read its artwork at all.
  int offShelfRow = -1;
  for (int row = 50; row < 1500; ++row) {
    if (!source.artworkRows.contains(row)) {
      offShelfRow = row;
      break;
    }
  }
  QVERIFY(offShelfRow >= 0);
  source.artworkRows.clear();
  mock.toggleFavorite(offShelfRow);
  QCoreApplication::processEvents();
  QVERIFY(!source.artworkRows.contains(offShelfRow));

  // Queue actions must see changes received while the Home page is closed.
  home.setActive(false);
  source.artworkRows.clear();
  mock.toggleFavorite(10);
  QVERIFY(home.enqueue("Demo", "", "demo-10"));
  // Toggling row 10 back may promote one newly eligible suggestion onto the shelf.
  QVERIFY(source.artworkRows.contains(10));
  QVERIFY(source.artworkRows.size() <= 2);
  QCOMPARE(home.queue().first().toMap().value("favorite").toBool(), favorite);
  games.setSourceEnabled("Demo", false);
  QVERIFY(!home.enqueue("Demo", "", "demo-11"));
  home.refresh();
  for (const auto& value : home.queue()) QVERIFY(!value.toMap().value("available").toBool());
  games.setSourceEnabled("Demo", true);
  source.artworkRows.clear();
  home.refresh();
  QVERIFY(!source.artworkRows.isEmpty());
  QVERIFY(source.artworkRows.size() < 50);
  for (const auto& value : home.queue()) QVERIFY(value.toMap().value("available").toBool());
}

void CoreTests::homeQueuePreservesIdentityAndStorage() {
  QTemporaryDir temp;
  const QString path = temp.filePath("library.sqlite3");
  MockGameModel source(nullptr, 4);
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  HomeModel home(&games, path);
  home.setActive(true);
  QVERIFY(home.enqueue("Demo", "", "demo-1"));
  QVERIFY(home.enqueue("Demo", "", "demo-2"));
  QVERIFY(home.enqueue("Demo", "", "demo-1"));
  QCOMPARE(home.queue().size(), 2);
  const auto second = home.queue()[1].toMap().value("queueKey").toString();
  QVERIFY(home.move(second, -1));
  QCOMPARE(home.queue()[0].toMap().value("appId").toString(), QString("demo-2"));
  HomeModel reopened(&games, path);
  reopened.refresh();
  QCOMPARE(reopened.queue(), home.queue());
  games.setSourceEnabled("Demo", false);
  home.refresh();
  QCOMPARE(home.queue().size(), 2);
  QVERIFY(!home.queue()[0].toMap().value("available").toBool());
  QVERIFY(home.recent().isEmpty());
  games.setSourceEnabled("Demo", true);
  home.refresh();
  QVERIFY(home.queue()[0].toMap().value("available").toBool());
  // Library filters are restored after revealing a game from Home.
  LibraryFilterModel filter;
  filter.setSourceModel(&games);
  filter.setSearchText("no matches");
  const auto state = filter.filterState();
  QVERIFY(filter.revealGame("Demo", "", "demo-1") >= 0);
  QVERIFY(filter.applyFilterState(state));
  QCOMPARE(filter.rowCount(), 0);
  // A write failure cannot erase or reorder the committed queue.
  const QString connection = "home-failure";
  {
    auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
    db.setDatabaseName(path);
    QVERIFY(db.open());
    QSqlQuery q(db);
    QVERIFY(q.exec("CREATE TRIGGER deny_queue BEFORE DELETE ON play_queue BEGIN SELECT "
                   "RAISE(ABORT,'test'); END"));
    const auto before = home.queue();
    QVERIFY(!home.remove(second));
    QCOMPARE(home.queue(), before);
    QVERIFY(!home.error().isEmpty());
    QVERIFY(q.exec("DROP TRIGGER deny_queue"));
  }
  QSqlDatabase::removeDatabase(connection);
  // Linking queued installations presents one entry and removes the whole group together.
  QVERIFY(games.linkGames(1, "Demo", "", "demo-2"));
  home.refresh();
  QCOMPARE(home.queue().size(), 1);
  QVERIFY(home.remove(home.queue()[0].toMap().value("queueKey").toString()));
  QVERIFY(home.queue().isEmpty());
  QVERIFY(home.enqueue("Demo", "", "demo-1"));
  QVERIFY(games.bulkOrganize({games.index(1).data(GameRoles::MetadataKey).toString()}, {{"hidden", true}}));
  home.refresh();
  QVERIFY(home.queue().isEmpty());
  QVERIFY(games.bulkOrganize({games.index(1).data(GameRoles::MetadataKey).toString()}, {{"hidden", false}}));
  home.refresh();
  QCOMPARE(home.queue().size(), 1);
  BackupPayload payload, read;
  QString error;
  QVERIFY2(BackupSnapshot::capture(path, {}, &payload, &error), qPrintable(error));
  QVERIFY2(BackupArchive::write(temp.filePath("queue.backup"), payload, &error), qPrintable(error));
  QVERIFY2(BackupArchive::read(temp.filePath("queue.backup"), &read, &error), qPrintable(error));
  QCOMPARE(read.library.value("play_queue"), payload.library.value("play_queue"));
  const auto target = temp.filePath("restored.sqlite3");
  QVERIFY2(BackupDatabase::restore(target, read, BackupDatabase::Mode::Replace, &error),
           qPrintable(error));
  HomeModel restored(&games, target);
  restored.refresh();
  QCOMPARE(restored.queue().size(), 1);
  QVERIFY(restored.enqueue("Demo", "", "demo-3"));
  QVERIFY2(BackupDatabase::restore(target, read, BackupDatabase::Mode::Merge, &error),
           qPrintable(error));
  restored.refresh();
  QCOMPARE(restored.queue().size(), 2);
  QCOMPARE(restored.queue()[1].toMap().value("appId").toString(), QString("demo-3"));
  auto legacy = read;
  legacy.library.remove("play_queue");
  QVERIFY2(BackupDatabase::restore(target, legacy, BackupDatabase::Mode::Replace, &error),
           qPrintable(error));
  restored.refresh();
  QCOMPARE(restored.queue().size(), 2);
}

void CoreTests::recordingPreferenceMigration() {
  QTemporaryDir temp;
  const auto path = temp.filePath("config.toml");
  AppSettings fresh(path);
  QVERIFY(fresh.trackPlaySessions());
  fresh.setTrackPlaySessions(false);
  AppSettings disabled(path);
  QVERIFY(!disabled.trackPlaySessions());
  disabled.setTrackPlaySessions(true);
  AppSettings enabled(path);
  QVERIFY(enabled.trackPlaySessions());
  writeFile(path, "[general]\nclose_after_launch = false\n");
  AppSettings legacy(path);
  QVERIFY(legacy.trackPlaySessions());
}

void CoreTests::homeQueueCapacityAndRecovery() {
  QTemporaryDir temp;
  const auto path = temp.filePath("library.sqlite3");
  MockGameModel source(nullptr, 101);
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  HomeModel home(&games, path);
  home.setActive(true);
  for (int i = 0; i < 100; ++i)
    QVERIFY(home.enqueue("Demo", "", QString("demo-%1").arg(i)));
  QCOMPARE(home.queue().size(), 100);
  QVERIFY(!home.enqueue("Demo", "", "demo-100"));
  const auto last = home.queue().last().toMap().value("queueKey").toString();
  QVERIFY(home.move(last, -1));
  QCOMPARE(home.queue()[98].toMap().value("queueKey").toString(), last);
  HomeModel reopened(&games, path);
  reopened.refresh();
  QCOMPARE(reopened.queue(), home.queue());
  games.setSourceEnabled("Demo", false);
  home.refresh();
  QCOMPARE(home.queue().size(), 100);
  for (const auto& entry : home.queue()) QVERIFY(!entry.toMap().value("available").toBool());
  QVERIFY(home.remove(last));
  games.setSourceEnabled("Demo", true);
  home.refresh();
  QCOMPARE(home.queue().size(), 99);
  QVERIFY(home.enqueue("Demo", "", "demo-100"));
  QCOMPARE(home.queue().size(), 100);
}

void CoreTests::sessionDisplayTitlesEmulatorPaths() {
  QCOMPARE(SessionDisplay::titleForGamePath(
               QStringLiteral("/data/Emulation/Games/Xbox/Dante's Inferno (USA)/default.xex")),
           QStringLiteral("Dante's Inferno (USA)"));
  QCOMPARE(SessionDisplay::titleForGamePath(QStringLiteral("/roms/super_mario_world.sfc")),
           QStringLiteral("super mario world"));
  QCOMPARE(SessionDisplay::titleForGamePath(QStringLiteral("/roms/psp/Persona 3 Portable.iso")),
           QStringLiteral("Persona 3 Portable"));
  QCOMPARE(SessionDisplay::titleForGamePath(QStringLiteral("/roms/ps3/Game Name/eboot.bin")),
           QStringLiteral("Game Name"));
  QCOMPARE(SessionDisplay::titleForGamePath(QString()), QStringLiteral("Unknown game"));
  QCOMPARE(SessionDisplay::titleForGamePath(QStringLiteral("   ")), QStringLiteral("Unknown game"));
  QCOMPARE(SessionDisplay::titleForGamePath(QStringLiteral("/")), QStringLiteral("Unknown game"));
}

void CoreTests::sessionStopperVerifiesProcessIdentity() {
  int sent = 0;
  const auto send = [&sent](qint64, int value) {
    sent = value;
    return true;
  };
  // The recorded identity: pid 100 started at procfs tick 10.
  const auto alive = [](qint64 pid, qint64 procStart) {
    return pid == 100 && procStart == 10;
  };

  QVERIFY(SessionStopper::terminate(0, 10, alive, send) == SessionStopper::Result::Refused);
  QVERIFY(SessionStopper::terminate(1, 10, alive, send) == SessionStopper::Result::Refused);
  QVERIFY(SessionStopper::terminate(100, -1, alive, send) == SessionStopper::Result::Refused);
  // A reused pid is never signalled: the start time has to match the recorded one.
  QVERIFY(SessionStopper::terminate(100, 99, alive, send) == SessionStopper::Result::NotRunning);
  QCOMPARE(sent, 0);
  QVERIFY(SessionStopper::terminate(100, 10, alive, send) == SessionStopper::Result::Signalled);
  QCOMPARE(sent, SIGTERM);
  QVERIFY(SessionStopper::forceKill(100, 10, alive, send) == SessionStopper::Result::Signalled);
  QCOMPARE(sent, SIGKILL);
  const auto refusing = [](qint64, int) { return false; };
  QVERIFY(SessionStopper::terminate(100, 10, alive, refusing) == SessionStopper::Result::NotRunning);
  QVERIFY(!SessionStopper::describe(SessionStopper::Result::Refused).isEmpty());
}

void CoreTests::sessionStoreReportsAndStopsLiveSessions() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));

  // A stand-in for a game that only closes when it is forced: it ignores the
  // polite stop, so the escalation the Now Playing view offers is exercised for
  // real against a live process.
  QProcess game;
  game.start(QStringLiteral("/bin/sh"),
             {QStringLiteral("-c"), QStringLiteral("trap '' TERM; printf 'ready\\n'; exec sleep 20")});
  QVERIFY(game.waitForStarted(5000));
  // The trap must be installed before the test can send SIGTERM. Wait for the
  // fixture's acknowledgement, then read only its own verified identity.
  QVERIFY(game.bytesAvailable() > 0 || game.waitForReadyRead(5000));
  QCOMPARE(game.readAllStandardOutput(), QByteArray("ready\n"));
  const qint64 pid = game.processId();
  QVERIFY(pid > 1);
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  QVERIFY(stat.open(QIODevice::ReadOnly));
  const auto raw = stat.readAll();
  const auto fields = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ');
  QVERIFY(fields.size() >= 20);
  const qint64 procStart = fields[19].toLongLong();
  QVERIFY(procStart > 0);
  QVERIFY(ProcFs::processAlive(pid, procStart));

  const QString gamePath =
      QStringLiteral("/data/Emulation/Games/Xbox/Dante's Inferno (USA)/default.xex");
  {
    const QString connection = QStringLiteral("test-now-playing");
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QVERIFY(SessionDatabase::beginSession(database, gamePath, QStringLiteral("Xenia"), now - 120,
                                          pid, procStart) > 0);
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }

  PlaySessionStore store(path);
  store.refreshNowPlaying();
  QCOMPARE(store.nowPlaying().size(), 1);
  const QVariantMap row = store.nowPlaying().first().toMap();
  QCOMPARE(row.value(QStringLiteral("name")).toString(), QStringLiteral("Dante's Inferno (USA)"));
  QCOMPARE(row.value(QStringLiteral("source")).toString(), QStringLiteral("Xenia"));
  QCOMPARE(row.value(QStringLiteral("pid")).toLongLong(), pid);
  QVERIFY(row.value(QStringLiteral("elapsedSeconds")).toLongLong() >= 120);
  QVERIFY(!row.value(QStringLiteral("stopping")).toBool());
  QVERIFY(!row.value(QStringLiteral("forceReady")).toBool());

  // Only a session the recorder is tracking can be stopped, and only while the
  // recorded process identity still matches.
  QVERIFY(!store.stopSession(pid, procStart + 1));
  QVERIFY(!store.stopSession(pid + 100000, procStart));

  QVERIFY(store.stopSession(pid, procStart));
  QCOMPARE(store.nowPlaying().first().toMap().value(QStringLiteral("stopping")).toBool(), true);
  QVERIFY(game.state() != QProcess::NotRunning);
  // A stop belongs to the recorded process identity, not to the pid. If the pid is
  // reused while a stop is pending, the new identity is not a session the recorder
  // verifies, so it is not listed and cannot be force-stopped off the old request.
  {
    const QString identity = QStringLiteral("test-stop-identity");
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, identity));
    QSqlQuery update(database);
    update.prepare(QStringLiteral(
        "UPDATE play_sessions SET proc_start = ? WHERE pid = ? AND ended_at = 0"));
    update.addBindValue(procStart + 7);
    update.addBindValue(pid);
    QVERIFY(update.exec());
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(identity);
  }
  store.refreshNowPlaying();
  // A row whose recorded identity no longer matches a live process is not shown,
  // and the pending stop for the old identity does not carry over to it.
  QVERIFY(store.nowPlaying().isEmpty());
  QVERIFY(!store.forceStopSession(pid, procStart + 7));
  QVERIFY(game.state() != QProcess::NotRunning);
  // Put the original identity back so the rest of the check exercises the real
  // stop path it was written for.
  {
    const QString identity = QStringLiteral("test-stop-identity");
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, identity));
    QSqlQuery restore(database);
    restore.prepare(QStringLiteral(
        "UPDATE play_sessions SET proc_start = ? WHERE pid = ? AND ended_at = 0"));
    restore.addBindValue(procStart);
    restore.addBindValue(pid);
    QVERIFY(restore.exec());
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(identity);
  }
  store.refreshNowPlaying();
  QCOMPARE(store.nowPlaying().size(), 1);
  // The pending stop was pruned when its identity disappeared, so the view no
  // longer reports a stop that was never answered, and the game is stoppable again.
  QVERIFY(!store.nowPlaying().first().toMap().value(QStringLiteral("stopping")).toBool());
  QVERIFY(!store.nowPlaying().first().toMap().value(QStringLiteral("forceReady")).toBool());
  QVERIFY(store.nowPlaying().first().toMap().value(QStringLiteral("stoppable")).toBool());
  // Re-issue the stop so the grace-period half of this check runs as intended.
  store.setStopGraceMs(150);
  QVERIFY(store.stopSession(pid, procStart));
  QCOMPARE(store.nowPlaying().first().toMap().value(QStringLiteral("stopping")).toBool(), true);
  // The grace period passes with the game still alive, so the view can offer the
  // forced stop instead of pretending the game exited.
  QTest::qWait(250);
  store.refreshNowPlaying();
  QCOMPARE(store.nowPlaying().first().toMap().value(QStringLiteral("forceReady")).toBool(), true);
  QVERIFY(game.state() != QProcess::NotRunning);

  QVERIFY(store.forceStopSession(pid, procStart));
  QVERIFY(game.waitForFinished(5000));
  store.refreshNowPlaying();
  QVERIFY(store.nowPlaying().isEmpty());
}

#include "CoreTestsLibrary.moc"
