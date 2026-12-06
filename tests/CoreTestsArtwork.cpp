#include "CoreTests.h"
#include "CoreTestSupport.h"

using namespace CoreTestSupport;

namespace {

// Records one session the way the recorder leaves it. An open session keeps ended_at at 0 and
// reports only the seconds flushed so far.
void addRecordedSession(QSqlDatabase& database, const QString& path, const QString& source,
                        qint64 startedAt, qint64 seconds, qint64 endedAt) {
  const qint64 id = SessionDatabase::beginSession(database, path, source, startedAt, 100, 100);
  QVERIFY2(id > 0, "the fixture session could not be opened");
  if (endedAt > 0)
    QVERIFY2(SessionDatabase::endSession(database, id, endedAt, seconds),
             "the fixture session could not be closed");
  else
    QVERIFY2(SessionDatabase::updateProgress(database, id, seconds, startedAt + seconds),
             "the fixture session could not be flushed");
}

// The achievement tables exactly as the app's own code creates them, so these figures are
// exercised against the real column set rather than an invented one.
void createAchievementTables(QSqlDatabase& database) {
  QSqlQuery query(database);
  QVERIFY(query.exec(QStringLiteral(
      "CREATE TABLE achievement_summary (app_id TEXT PRIMARY KEY, unlocked INTEGER NOT NULL, "
      "total INTEGER NOT NULL, source TEXT NOT NULL, updated_at INTEGER NOT NULL)")));
  QVERIFY(query.exec(QStringLiteral(
      "CREATE TABLE achievements (app_id TEXT NOT NULL, api_name TEXT NOT NULL, title TEXT NOT "
      "NULL, description TEXT, icon_url TEXT, icon_path TEXT, unlocked INTEGER NOT NULL, "
      "unlock_time INTEGER NOT NULL, rarity REAL NOT NULL, hidden INTEGER NOT NULL, "
      "current_progress REAL NOT NULL, maximum_progress REAL NOT NULL, source TEXT NOT NULL, "
      "PRIMARY KEY(app_id, api_name))")));
}

void addAchievement(QSqlDatabase& database, const QString& appId, const QString& apiName,
                    const QString& title, bool unlocked, qint64 unlockTime, double rarity,
                    const QString& source) {
  QSqlQuery query(database);
  query.prepare(QStringLiteral(
      "INSERT INTO achievements(app_id, api_name, title, description, icon_url, icon_path, "
      "unlocked, unlock_time, rarity, hidden, current_progress, maximum_progress, source) "
      "VALUES(?, ?, ?, '', '', '', ?, ?, ?, 0, 0, 1, ?)"));
  query.addBindValue(appId);
  query.addBindValue(apiName);
  query.addBindValue(title);
  query.addBindValue(unlocked ? 1 : 0);
  query.addBindValue(unlockTime);
  query.addBindValue(rarity);
  query.addBindValue(source);
  QVERIFY2(query.exec(), "the fixture achievement could not be stored");
}

// A source that can rescan and find the same games, or find more, so the library's reaction to
// each can be held to what it should be.
class RescanningSourceModel final : public QAbstractListModel {
public:
  explicit RescanningSourceModel(int games) : m_games(games) {}
  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override {
    return parent.isValid() ? 0 : m_games;
  }
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid() || index.row() >= m_games)
      return {};
    switch (role) {
    case GameRoles::Title:
      return QStringLiteral("Game %1").arg(index.row());
    case GameRoles::Source:
      return QStringLiteral("Rescanning");
    case GameRoles::Runner:
      return QString{};
    case GameRoles::AppId:
      return QStringLiteral("game-%1").arg(index.row());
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
  // A scan that finished and found exactly what was already there.
  void rescanFindingNothingNew() {
    beginResetModel();
    endResetModel();
  }
  // A scan that finished and found more games.
  void grow(int extra) {
    beginResetModel();
    m_games += extra;
    endResetModel();
  }
  void loseFirstGame() {
    beginResetModel();
    --m_games;
    ++m_offset;
    endResetModel();
  }

private:
  int m_games = 0;
  int m_offset = 0;
};

} // namespace

void CoreTests::statsReportRecordedPlayBesideLibraryTotals() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-totals");
  const int year = QDate::currentDate().year();
  const QDate day = QDate(year, 2, 10);
  const qint64 evening = QDateTime(day, QTime(20, 0)).toSecsSinceEpoch();
  const qint64 nextEvening = QDateTime(day.addDays(1), QTime(20, 0)).toSecsSinceEpoch();
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    addRecordedSession(database, QStringLiteral("/games/alpha.nsp"), QStringLiteral("Ryujinx"),
                       evening, 1800, evening + 1800);
    addRecordedSession(database, QStringLiteral("/games/alpha.nsp"), QStringLiteral("Ryujinx"),
                       nextEvening, 900, nextEvening + 900);
    addRecordedSession(database, QStringLiteral("/games/beta.iso"), QStringLiteral("PCSX2"),
                       evening, 600, evening + 600);
    // A session that recorded no play at all: it is a session row, but it must not count as a day
    // played or a game played, or the streak family disagrees with the hours above it.
    addRecordedSession(database, QStringLiteral("/games/alpha.nsp"), QStringLiteral("Ryujinx"),
                       evening + 2 * 86400, 0, evening + 2 * 86400);
    // Genres reach the library through the metadata layer, not from the source, so the fixture
    // seeds it the way identification does: one payload per game key, source + NUL + runner +
    // NUL + app id.
    QSqlQuery schema(database);
    QVERIFY(schema.exec(QStringLiteral(
        "CREATE TABLE game_metadata (game_key TEXT PRIMARY KEY, payload TEXT NOT NULL)")));
    const auto metadataKey = [](const QString& source, const QString& appId) {
      return source + QChar::Null + QChar::Null + appId;
    };
    QSqlQuery metadata(database);
    metadata.prepare(QStringLiteral("INSERT INTO game_metadata(game_key, payload) VALUES(?, ?)"));
    metadata.addBindValue(metadataKey(QStringLiteral("Ryujinx"), QStringLiteral("alpha")));
    metadata.addBindValue(
        QStringLiteral("{\"genres\":[\"Adventure\"],\"rating\":90,\"ratingCount\":12}"));
    QVERIFY(metadata.exec());
    metadata.addBindValue(metadataKey(QStringLiteral("PCSX2"), QStringLiteral("beta")));
    metadata.addBindValue(QStringLiteral("{\"genres\":[\"Role Playing\"]}"));
    QVERIFY(metadata.exec());
    // Completion is a current state the library keeps in its own organization table, created
    // here exactly as the library creates it so the read path is the real one.
    QSqlQuery organization(database);
    QVERIFY(organization.exec(QStringLiteral(
        "CREATE TABLE game_organization (source TEXT NOT NULL, runner TEXT NOT NULL, app_id TEXT "
        "NOT NULL, completion_status TEXT NOT NULL DEFAULT '', tags_json TEXT NOT NULL DEFAULT "
        "'[]', pinned INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(source, runner, app_id))")));
    QVERIFY(organization.exec(QStringLiteral(
        "INSERT INTO game_organization(source, runner, app_id, completion_status) "
        "VALUES('Ryujinx', '', 'alpha', 'Playing')")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  GameInsightsService insights(directory.path() + QStringLiteral("/insights.db"), &settings);
  GameMetadata metadata(path, &insights);

  StatsSourceModel source(
      {StatsGame{.title = QStringLiteral("Alpha"),
                 .source = QStringLiteral("Ryujinx"),
                 .system = QStringLiteral("switch"),
                 .appId = QStringLiteral("alpha"),
                 .path = QStringLiteral("/games/alpha.nsp"),
                 .genres = {QStringLiteral("Adventure")},
                 .playtimeSeconds = 36000,
                 .completion = QStringLiteral("Playing"),
                 .rating = 90,
                 .ratingCount = 12},
       StatsGame{.title = QStringLiteral("Beta"),
                 .source = QStringLiteral("PCSX2"),
                 .system = QStringLiteral("ps2"),
                 .appId = QStringLiteral("beta"),
                 .path = QStringLiteral("/games/beta.iso"),
                 .genres = {QStringLiteral("Role Playing")},
                 .playtimeSeconds = 7200}});
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  games.setMetadata(&metadata);
  PlayStats stats(&games, path);
  stats.setYear(year);
  stats.refresh();

  const QVariantMap headline = stats.headline();
  QCOMPARE(headline.value(QStringLiteral("recordedSeconds")).toLongLong(), qint64(3300));
  QCOMPARE(headline.value(QStringLiteral("recordedSessions")).toInt(), 4);
  // Still two days and two games: the session that recorded nothing is a session and no more.
  QCOMPARE(headline.value(QStringLiteral("daysPlayed")).toInt(), 2);
  QCOMPARE(headline.value(QStringLiteral("gamesPlayed")).toInt(), 2);
  QCOMPARE(headline.value(QStringLiteral("topGameTitle")).toString(), QStringLiteral("Alpha"));
  QCOMPARE(headline.value(QStringLiteral("topGameSeconds")).toLongLong(), qint64(2700));
  QCOMPARE(qRound(headline.value(QStringLiteral("topGameShare")).toDouble() * 100), 82);
  // The ranked list is the same recorded time as the headline, most played first, so the recap's
  // list and its hero figure can never disagree.
  QCOMPARE(stats.topGames().size(), 2);
  QCOMPARE(stats.topGames().at(0).toMap().value(QStringLiteral("title")).toString(),
           QStringLiteral("Alpha"));
  QCOMPARE(stats.topGames().at(0).toMap().value(QStringLiteral("seconds")).toLongLong(), qint64(2700));
  QCOMPARE(stats.topGames().at(1).toMap().value(QStringLiteral("title")).toString(),
           QStringLiteral("Beta"));
  QCOMPARE(stats.topGames().at(1).toMap().value(QStringLiteral("seconds")).toLongLong(), qint64(600));
  // The library's own totals sit beside the recorded ones and are never mixed into them.
  QCOMPARE(headline.value(QStringLiteral("librarySeconds")).toLongLong(), qint64(43200));
  QCOMPARE(headline.value(QStringLiteral("libraryGames")).toInt(), 2);
  QCOMPARE(stats.headline().value(QStringLiteral("allTimeRecordedSeconds")).toLongLong(), qint64(3300));
  QCOMPARE(stats.periodLabel(), QString::number(year));

  // Days off count only from the day recording started, not from 1 January: the days before the
  // recorder existed are not days the player chose to skip, and reporting them would make a
  // three-week window look like a year of neglect.
  {
    const int windowDays = qMax(0, day.daysTo(QDate::currentDate()) + 1);
    QCOMPARE(stats.streaks().value(QStringLiteral("daysOff")).toInt(), qMax(0, windowDays - 2));
  }

  // Every breakdown is a part of the recorded whole.
  QCOMPARE(stats.bySource().size(), 2);
  const QVariantMap topSource = stats.bySource().at(0).toMap();
  QCOMPARE(topSource.value(QStringLiteral("name")).toString(), QStringLiteral("Ryujinx"));
  QCOMPARE(topSource.value(QStringLiteral("seconds")).toLongLong(), qint64(2700));
  // Three session rows for Ryujinx: two with play and the zero-length one, which is a session and
  // no more. Its seconds are unchanged, which is what the row reports.
  QCOMPARE(topSource.value(QStringLiteral("sessions")).toInt(), 3);
  QCOMPARE(topSource.value(QStringLiteral("games")).toInt(), 1);
  QCOMPARE(stats.bySource().at(1).toMap().value(QStringLiteral("name")).toString(),
           QStringLiteral("PCSX2"));

  // The system comes from the library's own row for the game, not from a guess at the emulator.
  QCOMPARE(stats.bySystem().size(), 2);
  const QVariantMap topSystem = stats.bySystem().at(0).toMap();
  QCOMPARE(topSystem.value(QStringLiteral("name")).toString(), QStringLiteral("Nintendo Switch"));
  QCOMPARE(topSystem.value(QStringLiteral("console")).toBool(), true);

  // Genre time is attributed through the same path mapping, so it agrees with the game's time.
  const QVariantList genres = stats.library().value(QStringLiteral("genres")).toList();
  QCOMPARE(genres.size(), 2);
  QCOMPARE(genres.at(0).toMap().value(QStringLiteral("name")).toString(),
           QStringLiteral("Adventure"));
  QCOMPARE(genres.at(0).toMap().value(QStringLiteral("seconds")).toLongLong(), qint64(2700));
  QCOMPARE(stats.library().value(QStringLiteral("systems")).toInt(), 2);
  QCOMPARE(stats.library().value(QStringLiteral("topRated")).toList().size(), 1);
  const QVariantList completions = stats.library().value(QStringLiteral("completions")).toList();
  QCOMPARE(completions.size(), 1);
  // The library normalises completion to a lowercase id, and the screen labels it from that id.
  QCOMPARE(completions.at(0).toMap().value(QStringLiteral("status")).toString(),
           QStringLiteral("playing"));
}

void CoreTests::largeStatsDatasetStaysBounded() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-100000");
  const int year = QDate::currentDate().year();
  const qint64 start = QDateTime(QDate(year, 1, 2), QTime(0, 0)).toSecsSinceEpoch();
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QVERIFY(database.transaction());
    QSqlQuery insert(database);
    QVERIFY(insert.prepare(QStringLiteral(
        "INSERT INTO play_sessions(game_path, source, started_at, ended_at, seconds, "
        "heartbeat_at, session_key) VALUES(?, 'Benchmark', ?, ?, 60, ?, ?)")));
    for (int index = 0; index < 100000; ++index) {
      const qint64 at = start + index * 60LL;
      insert.bindValue(0, QStringLiteral("/bench/%1.nsp").arg(index % 100));
      insert.bindValue(1, at);
      insert.bindValue(2, at + 60);
      insert.bindValue(3, at + 60);
      insert.bindValue(4, QStringLiteral("bench-%1").arg(index));
      QVERIFY(insert.exec());
    }
    QVERIFY(database.commit());
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  QVector<StatsGame> rows;
  rows.reserve(10000);
  for (int index = 0; index < 10000; ++index) {
    rows.append(StatsGame{.title = QStringLiteral("Benchmark %1").arg(index),
                          .source = QStringLiteral("Benchmark"),
                          .system = QStringLiteral("switch"),
                          .appId = QStringLiteral("bench-%1").arg(index),
                          .path = QStringLiteral("/bench/%1.nsp").arg(index),
                          .playtimeSeconds = 60});
  }
  StatsSourceModel source(std::move(rows));
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  PlayStats stats(&games, path);
  QElapsedTimer timer;
  timer.start();
  stats.refresh();
  const qint64 elapsed = timer.elapsed();
  qInfo() << "10,000 games + 100,000 sessions refreshed in" << elapsed << "ms";
  QVERIFY2(elapsed < 10000, qPrintable(QStringLiteral("large Stats refresh took %1 ms")
                                          .arg(elapsed)));
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSessions")).toInt(), 100000);
}

void CoreTests::statsLimitFiguresToTheChosenPeriod() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-period");
  const int year = QDate::currentDate().year();
  const qint64 thisYear = QDateTime(QDate(year, 2, 10), QTime(20, 0)).toSecsSinceEpoch();
  const qint64 lastYear = QDateTime(QDate(year - 1, 2, 10), QTime(20, 0)).toSecsSinceEpoch();
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    addRecordedSession(database, QStringLiteral("/games/alpha.nsp"), QStringLiteral("Ryujinx"),
                       thisYear, 1200, thisYear + 1200);
    addRecordedSession(database, QStringLiteral("/games/alpha.nsp"), QStringLiteral("Ryujinx"),
                       lastYear, 3600, lastYear + 3600);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  StatsSourceModel source({StatsGame{.title = QStringLiteral("Alpha"),
                                     .source = QStringLiteral("Ryujinx"),
                                     .system = QStringLiteral("switch"),
                                     .appId = QStringLiteral("alpha"),
                                     .path = QStringLiteral("/games/alpha.nsp"),
                                     .playtimeSeconds = 4800}});
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  PlayStats stats(&games, path);

  stats.setYear(year);
  stats.refresh();
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSeconds")).toLongLong(), qint64(1200));
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSessions")).toInt(), 1);
  // All time keeps everything, and says so in the period label.
  stats.setPeriod(QStringLiteral("all"));
  stats.refresh();
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSeconds")).toLongLong(), qint64(4800));
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSessions")).toInt(), 2);
  QCOMPARE(stats.headline().value(QStringLiteral("allTimeRecordedSeconds")).toLongLong(),
           qint64(4800));
  QCOMPARE(stats.periodLabel(), QStringLiteral("All time"));

  // A year before recording started reports nothing rather than borrowing another year's play.
  stats.setPeriod(QStringLiteral("year"));
  stats.setYear(year - 5);
  stats.refresh();
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSeconds")).toLongLong(), qint64(0));
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSessions")).toInt(), 0);
  QVERIFY(stats.windowNote().contains(QString::number(year - 5)));

  // Back in the chosen year: the game was already played last year, so it is not a first-time
  // play this year, and the year-long gap between the two sessions is a return.
  stats.setYear(year);
  stats.refresh();
  QCOMPARE(stats.backlog().value(QStringLiteral("firstTimeGames")).toInt(), 0);
  QCOMPARE(stats.backlog().value(QStringLiteral("returns")).toInt(), 1);
  QCOMPARE(stats.backlog().value(QStringLiteral("longestGapDays")).toLongLong(),
           (thisYear - (lastYear + 3600)) / 86400);
}

void CoreTests::statsSpreadPlayAcrossTheHoursItHappened() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-hours");
  const int year = QDate::currentDate().year();
  // Half past ten at night for two hours: the play belongs to three clock hours and two days.
  const qint64 start = QDateTime(QDate(year, 2, 10), QTime(22, 30)).toSecsSinceEpoch();
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    addRecordedSession(database, QStringLiteral("/games/alpha.nsp"), QStringLiteral("Ryujinx"),
                       start, 7200, start + 7200);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  StatsSourceModel source({StatsGame{.title = QStringLiteral("Alpha"),
                                     .source = QStringLiteral("Ryujinx"),
                                     .system = QStringLiteral("switch"),
                                     .appId = QStringLiteral("alpha"),
                                     .path = QStringLiteral("/games/alpha.nsp"),
                                     .playtimeSeconds = 7200}});
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  PlayStats stats(&games, path);
  stats.setYear(year);
  stats.refresh();

  QCOMPARE(stats.byHour().size(), 24);
  const auto hourSeconds = [&stats](int hour) {
    return stats.byHour().at(hour).toMap().value(QStringLiteral("seconds")).toLongLong();
  };
  QCOMPARE(hourSeconds(22), qint64(1800)); // 22:30 to 23:00
  QCOMPARE(hourSeconds(23), qint64(3600)); // 23:00 to midnight
  QCOMPARE(hourSeconds(0), qint64(1800));  // midnight to 00:30
  qint64 hourTotal = 0;
  for (const QVariant& entry : stats.byHour())
    hourTotal += entry.toMap().value(QStringLiteral("seconds")).toLongLong();
  QCOMPARE(hourTotal, qint64(7200));
  QCOMPARE(stats.byWeekday().size(), 7);
  qint64 weekdayTotal = 0;
  for (const QVariant& entry : stats.byWeekday())
    weekdayTotal += entry.toMap().value(QStringLiteral("seconds")).toLongLong();
  QCOMPARE(weekdayTotal, qint64(7200));
  // Two clock hours land on the next day, and the play counts there too.
  QCOMPARE(stats.byWeekday().at(QDate(year, 2, 11).dayOfWeek() - 1)
               .toMap()
               .value(QStringLiteral("seconds"))
               .toLongLong(),
           qint64(1800));
  // The session remains one session, but both calendar dates contain recorded play.
  QCOMPARE(stats.headline().value(QStringLiteral("daysPlayed")).toInt(), 2);
  QCOMPARE(stats.sessionShape().value(QStringLiteral("count")).toInt(), 1);
}

void CoreTests::statsSurviveOpenSessionsAndSparseMetadata() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-sparse");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    database.close();
  }

  // A library row with no genres, no system and a path nothing was recorded under.
  StatsSourceModel source({StatsGame{.title = QStringLiteral("Sparse"),
                                     .source = QStringLiteral("Ryujinx"),
                                     .appId = QStringLiteral("sparse"),
                                     .path = QStringLiteral("/games/elsewhere.nsp"),
                                     .playtimeSeconds = 5000}});
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  PlayStats stats(&games, path);
  stats.refresh();

  // Nothing recorded yet is said plainly rather than shown as a row of zeroes.
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSeconds")).toLongLong(), qint64(0));
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSessions")).toInt(), 0);
  QCOMPARE(stats.windowNote(), QStringLiteral("Nothing has been recorded yet."));
  QCOMPARE(stats.streaks().value(QStringLiteral("longestRun")).toInt(), 0);
  QCOMPARE(stats.library().value(QStringLiteral("games")).toInt(), 1);

  // An open session keeps ended_at at 0 and reports the seconds flushed so far, and a path the
  // library does not know still counts and still gets a readable name.
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    addRecordedSession(database, QStringLiteral("/tmp/stats-fixture/orphan.nsp"),
                       QStringLiteral("Ryujinx"), 1700000000, 1200, 0);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
  // All time, because the open session below is old and a year period would exclude it. That
  // is the point of the fixture: the counts follow the chosen period exactly.
  stats.setPeriod(QStringLiteral("all"));
  stats.refresh();

  QCOMPARE(stats.headline().value(QStringLiteral("recordedSeconds")).toLongLong(), qint64(1200));
  QCOMPARE(stats.headline().value(QStringLiteral("recordedSessions")).toInt(), 1);
  QCOMPARE(stats.headline().value(QStringLiteral("gamesPlayed")).toInt(), 1);
  QVERIFY2(stats.headline().value(QStringLiteral("topGameTitle")).toString().contains(
               QStringLiteral("orphan")),
           qPrintable(QStringLiteral("unexpected title for an unknown path: %1")
                          .arg(stats.headline().value(QStringLiteral("topGameTitle")).toString())));
  QCOMPARE(stats.sessionShape().value(QStringLiteral("count")).toInt(), 1);
  QCOMPARE(stats.sessionShape().value(QStringLiteral("averageSeconds")).toLongLong(), qint64(1200));
  // Missing metadata is reported as missing, not invented.
  QCOMPARE(stats.library().value(QStringLiteral("genres")).toList().size(), 0);
  QCOMPARE(stats.library().value(QStringLiteral("systems")).toInt(), 0);
  QCOMPARE(stats.library().value(QStringLiteral("topRated")).toList().size(), 0);
  QCOMPARE(stats.library().value(QStringLiteral("completions")).toList().size(), 0);
  QVERIFY(!stats.windowNote().isEmpty());
}

void CoreTests::statsCountStreaksReturnsAndFirstTimePlays() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-streaks");
  const QDate today = QDate::currentDate();
  const qint64 todayStart = QDateTime(today, QTime(20, 0)).toSecsSinceEpoch();
  const qint64 yesterdayStart = QDateTime(today.addDays(-1), QTime(20, 0)).toSecsSinceEpoch();
  const qint64 twoDaysAgoStart = QDateTime(today.addDays(-2), QTime(20, 0)).toSecsSinceEpoch();
  const qint64 comebackStart = QDateTime(QDate(2025, 12, 1), QTime(20, 0)).toSecsSinceEpoch();
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    addRecordedSession(database, QStringLiteral("/games/steady.nsp"), QStringLiteral("Ryujinx"),
                       twoDaysAgoStart, 600, twoDaysAgoStart + 600);
    addRecordedSession(database, QStringLiteral("/games/steady.nsp"), QStringLiteral("Ryujinx"),
                       yesterdayStart, 600, yesterdayStart + 600);
    addRecordedSession(database, QStringLiteral("/games/steady.nsp"), QStringLiteral("Ryujinx"),
                       todayStart, 600, todayStart + 600);
    addRecordedSession(database, QStringLiteral("/games/comeback.nsp"), QStringLiteral("Ryujinx"),
                       comebackStart, 600, comebackStart + 600);
    addRecordedSession(database, QStringLiteral("/games/comeback.nsp"), QStringLiteral("Ryujinx"),
                       todayStart + 60, 600, todayStart + 660);
    addRecordedSession(database, QStringLiteral("/games/once.nsp"), QStringLiteral("Ryujinx"),
                       todayStart + 120, 300, todayStart + 420);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  UnifiedGameModel games(path);
  PlayStats stats(&games, path);
  // All time, so a run crossing the new year is still one run.
  stats.setPeriod(QStringLiteral("all"));
  stats.refresh();

  // Four days were played in all: three consecutive ones, plus the return a year earlier.
  QCOMPARE(stats.streaks().value(QStringLiteral("daysPlayed")).toInt(), 4);
  QCOMPARE(stats.streaks().value(QStringLiteral("longestRun")).toInt(), 3);
  QCOMPARE(stats.streaks().value(QStringLiteral("currentRun")).toInt(), 3);
  QVERIFY(stats.streaks().value(QStringLiteral("daysOff")).toInt() > 0);
  QCOMPARE(stats.streaks().value(QStringLiteral("lastDay")).toString(), today.toString(Qt::ISODate));

  const QVariantMap backlog = stats.backlog();
  // All time, so every game's first recorded session falls inside the period, and the two
  // games whose only session is here are one-and-done. The year-scoped readings of these same
  // figures are pinned in statsLimitFiguresToTheChosenPeriod, which uses fixed dates.
  QCOMPARE(backlog.value(QStringLiteral("firstTimeGames")).toInt(), 3);
  QCOMPARE(backlog.value(QStringLiteral("oneAndDone")).toInt(), 1);
  QCOMPARE(backlog.value(QStringLiteral("returns")).toInt(), 1);
  // The gap is measured from the end of the previous session for the same game.
  QCOMPARE(backlog.value(QStringLiteral("longestGapDays")).toLongLong(),
           (todayStart + 60 - (comebackStart + 600)) / 86400);
  const QVariantList returns = backlog.value(QStringLiteral("returnsList")).toList();
  QCOMPARE(returns.size(), 1);
  QVERIFY(returns.at(0).toMap().value(QStringLiteral("title")).toString().contains(
      QStringLiteral("comeback")));
}

void CoreTests::statsReportAchievementsAndNameTheRecordedWindow() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.path() + QStringLiteral("/library.sqlite3");
  const QString connection = QStringLiteral("stats-achievements");
  const int year = QDate::currentDate().year();
  const qint64 inPeriod = QDateTime(QDate(year, 3, 1), QTime(12, 0)).toSecsSinceEpoch();
  const qint64 beforePeriod = QDateTime(QDate(year - 1, 5, 1), QTime(12, 0)).toSecsSinceEpoch();
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    createAchievementTables(database);
    addAchievement(database, QStringLiteral("alpha"), QStringLiteral("FIRST_STEPS"),
                   QStringLiteral("First Steps"), true, inPeriod, 0.05,
                   QStringLiteral("steam-web"));
    addAchievement(database, QStringLiteral("alpha"), QStringLiteral("OLD"),
                   QStringLiteral("Long Ago"), true, beforePeriod, 0.4,
                   QStringLiteral("steam-web"));
    addAchievement(database, QStringLiteral("alpha"), QStringLiteral("LOCKED"),
                   QStringLiteral("Not Yet"), false, 0, 0.0, QStringLiteral("steam-web"));
    // An unlock with no rarity at all, the way RetroAchievements reports them, in a year of its own.
    addAchievement(database, QStringLiteral("ra-1"), QStringLiteral("RA_ONE"),
                   QStringLiteral("No Rarity"), true,
                   QDateTime(QDate(year - 2, 6, 1), QTime(12, 0)).toSecsSinceEpoch(), 0.0,
                   QStringLiteral("retroachievements"));
    // A session in the period, so recording starts after the year began and the note has to say so.
    addRecordedSession(database, QStringLiteral("/games/alpha.exe"), QStringLiteral("Xenia"),
                       inPeriod, 900, inPeriod + 900);
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  StatsSourceModel source({StatsGame{.title = QStringLiteral("Alpha"),
                                     .source = QStringLiteral("Steam"),
                                     .appId = QStringLiteral("alpha"),
                                     .path = QStringLiteral("/games/alpha.exe"),
                                     .playtimeSeconds = 900}});
  UnifiedGameModel games(path);
  games.addSourceModel(&source);
  PlayStats stats(&games, path);
  stats.setYear(year);
  stats.refresh();

  const QVariantMap achievements = stats.achievements();
  QCOMPARE(achievements.value(QStringLiteral("unlockedInPeriod")).toLongLong(), qint64(1));
  // Three unlocked in all (two Steam, one with no rarity) out of four cached rows.
  QCOMPARE(achievements.value(QStringLiteral("unlockedTotal")).toLongLong(), qint64(3));
  QCOMPARE(achievements.value(QStringLiteral("known")).toLongLong(), qint64(4));
  QCOMPARE(qRound(achievements.value(QStringLiteral("rate")).toDouble() * 100), 75);
  const QVariantMap rarest = achievements.value(QStringLiteral("rarest")).toMap();
  QCOMPARE(rarest.value(QStringLiteral("title")).toString(), QStringLiteral("First Steps"));
  QVERIFY(qAbs(rarest.value(QStringLiteral("rarity")).toDouble() - 0.05) < 1e-9);
  QCOMPARE(rarest.value(QStringLiteral("basis")).toString(), QStringLiteral("rarity"));
  // The achievement's game is named from the library's own identity, across source naming.
  QCOMPARE(rarest.value(QStringLiteral("gameTitle")).toString(), QStringLiteral("Alpha"));

  // A source that publishes no rarity must not read as "nothing unlocked". RetroAchievements rows
  // carry rarity zero, and the period below holds only one of those, so the figure falls back to
  // the newest unlock and says its basis is recency rather than rarity.
  stats.setYear(year - 2);
  stats.refresh();
  const QVariantMap unlockOnly = stats.achievements();
  QCOMPARE(unlockOnly.value(QStringLiteral("unlockedInPeriod")).toLongLong(), qint64(1));
  const QVariantMap latest = unlockOnly.value(QStringLiteral("rarest")).toMap();
  QCOMPARE(latest.value(QStringLiteral("title")).toString(), QStringLiteral("No Rarity"));
  QCOMPARE(latest.value(QStringLiteral("basis")).toString(), QStringLiteral("recent"));
  stats.setYear(year);
  stats.refresh();

  // The card and the screen both repeat what the recorded figures really cover.
  QCOMPARE(stats.recordingStartsAt(), inPeriod);
  QVERIFY2(stats.windowNote().contains(QStringLiteral("Recording starts")),
           qPrintable(stats.windowNote()));
  QVERIFY2(stats.windowNote().contains(QString::number(year)), qPrintable(stats.windowNote()));
}

void CoreTests::titleFlickerDoesNotFragmentASession() {
  // A game an emulator loaded from its own file picker is identified only by the
  // emulator's window title, and that title is not stable: a save dialog, a menu, or a
  // slow compositor answer can leave it unresolved for a poll. One missed poll used to
  // end the session and open a new row, so a single play session became a list of
  // fragments and the emulator's last-played was rewritten at every split.
  const QString connection = QStringLiteral("test-title-flicker");
  QSqlDatabase database;
  QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));
  // A long-lived process whose title flickers, and which really is alive throughout.
  QProcess standIn;
  standIn.start(QStringLiteral("/bin/sh"),
                {QStringLiteral("-c"), QStringLiteral("sleep 120")});
  QVERIFY(standIn.waitForStarted(5000));
  const qint64 pid = standIn.processId();
  const QString game = QStringLiteral("/roms/flicker.chd");

  SessionMatch resolved;
  resolved.pid = pid;
  // procStart <= 0 marks a title match, which is the case under test.
  resolved.procStart = -1;
  resolved.gamePath = game;
  resolved.emulator = QStringLiteral("RetroArch");
  resolved.rescanSource = QStringLiteral("RetroArch");

  qint64 nowMs = 0;
  SessionRecorder recorder(database, [&nowMs] { return nowMs; });
  // Flush on every poll, so what is billed is visible in the row as the test runs.
  recorder.setFlushIntervalMs(1);
  // Poll 1 and 2 resolve; poll 3 is the flicker; poll 4 resolves again.
  for (int poll = 0; poll < 4; ++poll) {
    nowMs += 5000;
    const bool resolves = poll != 2;
    recorder.sync(resolves ? QVector<SessionMatch>{resolved} : QVector<SessionMatch>{},
                  1000 + poll * 5);
  }
  QCOMPARE(recorder.activeCount(), 1);
  QCOMPARE(recorder.takeRescanRequests().size(), 0);
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(seconds), 0) FROM play_sessions")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
    // Time keeps being billed while the title flickers, because the process is alive.
    QVERIFY2(query.value(1).toLongLong() >= 9,
             qPrintable(QStringLiteral("only %1 seconds billed across a title flicker")
                            .arg(query.value(1).toLongLong())));
  }
  // When the process really goes, the session closes straight away and no time after the
  // exit is billed.
  standIn.kill();
  standIn.waitForFinished(3000);
  nowMs += 5000;
  recorder.sync({}, 2000);
  QCOMPARE(recorder.activeCount(), 0);
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM play_sessions WHERE ended_at = 0")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 0);
  }
  database.close();
  database = {};
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::titleIndexRebuildsOnlyWhenACacheChanges() {
  // The recorder shares the library database and writes to it constantly, and its own
  // writes move the write-ahead log's timestamp. A file-based guard for the title index
  // therefore rebuilt the whole index on every poll while a game ran. The change token
  // has to ignore those writes while still noticing a scan.
  QSqlDatabase database;
  QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), "test-title-token"));
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("CREATE TABLE ryujinx_games(game_id TEXT PRIMARY KEY, "
                                      "path TEXT, name TEXT)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO ryujinx_games(game_id, path, name) VALUES('a', '/g/a.nsp', 'Game A')")));
    QVERIFY(query.exec(QStringLiteral("CREATE TABLE melonds_games(game_id TEXT PRIMARY KEY, "
                                      "path TEXT, name TEXT)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO melonds_games(game_id, path, name) VALUES('IPKE', '/g/ds.nds', "
        "'DS Homebrew Demo')")));
    QVERIFY(query.exec(QStringLiteral("CREATE TABLE rpcs3_games(game_id TEXT PRIMARY KEY, "
                                      "path TEXT, name TEXT)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO rpcs3_games(game_id, path, name) VALUES('BLUS00002', '/g/ps3.elf', "
        "'PS3 Homebrew Demo')")));
    QVERIFY(query.exec(QStringLiteral("CREATE TABLE ppsspp_games(game_id TEXT PRIMARY KEY, "
                                      "path TEXT, name TEXT)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO ppsspp_games(game_id, path, name) VALUES('ULUS00002', '/g/psp.pbp', "
        "'PSP Homebrew Demo')")));
  }
  const qint64 before = SessionTitleIndex::cacheChangeToken(database);
  QVERIFY(before != 0);
  // The recorder's own session writes must not move the token, or every poll rebuilds.
  {
    const qint64 id = SessionDatabase::beginSession(database, "/g/a.nsp", "Ryujinx", 100, 5, 5);
    QVERIFY(id > 0);
    QVERIFY(SessionDatabase::updateProgress(database, id, 60, 200));
    QVERIFY(SessionDatabase::endSession(database, id, 300, 60));
  }
  QCOMPARE(SessionTitleIndex::cacheChangeToken(database), before);
  // A scan that adds a game must move it.
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO ryujinx_games(game_id, path, name) VALUES('b', '/g/b.nsp', 'Game B')")));
  }
  const qint64 afterAdd = SessionTitleIndex::cacheChangeToken(database);
  QVERIFY2(afterAdd != before, "a scan that added a game did not change the token");
  // A rescan rewrites rows in place without changing how many there are, which is what
  // the source models do, so a changed title has to move the token too.
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "UPDATE ryujinx_games SET name = 'Game B (renamed)' WHERE game_id = 'b'")));
  }
  QVERIFY2(SessionTitleIndex::cacheChangeToken(database) != afterAdd,
           "a rescan that renamed a game did not change the token");
  // Reading the same tables twice in a row is stable, so the guard does not rebuild for
  // no reason.
  QCOMPARE(SessionTitleIndex::cacheChangeToken(database),
           SessionTitleIndex::cacheChangeToken(database));
  SessionTitleIndex index;
  QVERIFY(index.refresh(database));
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("melonDS 1.1 - DS Homebrew Demo"),
                                    QStringLiteral("melonDS")),
           QStringLiteral("/g/ds.nds"));
  QCOMPARE(index.pathForGameId(QStringLiteral("IPKE"), QStringLiteral("melonDS")),
           QStringLiteral("/g/ds.nds"));
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("RPCS3 0.0.42 - PS3 Homebrew Demo"),
                                    QStringLiteral("RPCS3")),
           QStringLiteral("/g/ps3.elf"));
  QCOMPARE(index.pathForGameId(QStringLiteral("BLUS00002"), QStringLiteral("RPCS3")),
           QStringLiteral("/g/ps3.elf"));
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("PPSSPP 1.20 - PSP Homebrew Demo"),
                                    QStringLiteral("PPSSPP")),
           QStringLiteral("/g/psp.pbp"));
  QCOMPARE(index.pathForGameId(QStringLiteral("ULUS00002"), QStringLiteral("PPSSPP")),
           QStringLiteral("/g/psp.pbp"));
  database.close();
  database = {};
  QSqlDatabase::removeDatabase("test-title-token");
}

void CoreTests::shippedProfilesMatchCemuWua() {
  QString error;
  const auto profiles = ProcessMatcher::load(
      QStringLiteral(OMAKADE_FIXTURE_DIR "/../../resources/sessiond-profiles.json"), &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  for (const QString& extension : {QStringLiteral("wua"), QStringLiteral("WUA")}) {
    const QString game = "/games/Breath of the Wild." + extension;
    const QVector<ProcessSnapshot> processes = {
        {.pid = 10, .procStart = 100, .comm = "Cemu", .arguments = {"/usr/bin/Cemu", "-g", game}},
        {.pid = 11, .procStart = 101, .comm = "rsync", .arguments = {"rsync", game}}};
    const auto matches = ProcessMatcher::match(processes, profiles);
    QCOMPARE(matches.size(), 1);
    QCOMPARE(matches.first().pid, qint64(10));
    QCOMPARE(matches.first().gamePath, game);
    QCOMPARE(matches.first().emulator, QString("Cemu"));
  }
  const QString dsGame = QStringLiteral("/games/Homebrew.nds");
  const QVector<ProcessSnapshot> dsProcesses = {
      {.pid = 12, .procStart = 102, .comm = "melonDS", .arguments = {"/usr/bin/melonDS", dsGame}},
      {.pid = 13, .procStart = 103, .comm = "rsync", .arguments = {"rsync", dsGame}}};
  const auto dsMatches = ProcessMatcher::match(dsProcesses, profiles);
  QCOMPARE(dsMatches.size(), 1);
  QCOMPARE(dsMatches.first().pid, qint64(12));
  QCOMPARE(dsMatches.first().gamePath, dsGame);
  QCOMPARE(dsMatches.first().emulator, QString("melonDS"));
  const QString ps3Game = QStringLiteral("/games/PS3 Homebrew.elf");
  const QVector<ProcessSnapshot> ps3Processes = {
      {.pid = 14, .procStart = 104, .comm = "rpcs3",
       .arguments = {"/usr/bin/rpcs3", "--no-gui", ps3Game}},
      {.pid = 15, .procStart = 105, .comm = "rsync", .arguments = {"rsync", ps3Game}}};
  const auto ps3Matches = ProcessMatcher::match(ps3Processes, profiles);
  QCOMPARE(ps3Matches.size(), 1);
  QCOMPARE(ps3Matches.first().pid, qint64(14));
  QCOMPARE(ps3Matches.first().gamePath, ps3Game);
  QCOMPARE(ps3Matches.first().emulator, QString("RPCS3"));
  const QVector<ProcessSnapshot> appRunProcesses = {
      {.pid = 16,
       .procStart = 106,
       .comm = "AppRun.wrapped",
       .arguments = {"/opt/rpcs3/AppRun.wrapped", "--no-gui", ps3Game},
       .exePath = "/opt/rpcs3/AppRun.wrapped"}};
  const auto appRunMatches = ProcessMatcher::match(appRunProcesses, profiles);
  QCOMPARE(appRunMatches.size(), 1);
  QCOMPARE(appRunMatches.first().emulator, QString("RPCS3"));
  QCOMPARE(appRunMatches.first().gamePath, ps3Game);
  const QString pspGame = QStringLiteral("/games/PSP Homebrew.pbp");
  const QVector<ProcessSnapshot> pspProcesses = {
      {.pid = 17, .procStart = 107, .comm = "PPSSPPSDL", .arguments = {"PPSSPPSDL", pspGame}},
      {.pid = 18, .procStart = 108, .comm = "rsync", .arguments = {"rsync", pspGame}}};
  const auto pspMatches = ProcessMatcher::match(pspProcesses, profiles);
  QCOMPARE(pspMatches.size(), 1);
  QCOMPARE(pspMatches.first().emulator, QString("PPSSPP"));
  QCOMPARE(pspMatches.first().gamePath, pspGame);
}

void CoreTests::shippedProfilesMatchXenia() {
  QString error;
  const auto profiles = ProcessMatcher::load(
      QStringLiteral(OMAKADE_FIXTURE_DIR "/../../resources/sessiond-profiles.json"), &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  for (const QString& extension : {QStringLiteral("iso"), QStringLiteral("xex"), QStringLiteral("zar")}) {
    const QString game = QStringLiteral("/games/Dante's Inferno.") + extension;
    const QVector<ProcessSnapshot> processes = {
        {.pid = 10, .procStart = 100, .comm = "xenia_canary", .arguments = {"/usr/bin/xenia_canary", game}},
        {.pid = 11, .procStart = 101, .comm = "rsync", .arguments = {"rsync", game}}};
    const auto matches = ProcessMatcher::match(processes, profiles);
    QCOMPARE(matches.size(), 1);
    QCOMPARE(matches.first().pid, qint64(10));
    QCOMPARE(matches.first().gamePath, game);
    QCOMPARE(matches.first().emulator, QString("Xenia"));
  }
  const QVector<ProcessSnapshot> hyphenated = {
      {.pid = 12, .procStart = 102, .comm = "xenia-canary", .arguments = {"/usr/bin/xenia-canary", "/games/Game.iso"}}};
  const auto hyphenMatches = ProcessMatcher::match(hyphenated, profiles);
  QCOMPARE(hyphenMatches.size(), 1);
  QCOMPARE(hyphenMatches.first().emulator, QString("Xenia"));
}

void CoreTests::shippedProfilesMatchLichii() {
  QString error;
  const auto profiles = ProcessMatcher::load(
      QStringLiteral(OMAKADE_FIXTURE_DIR "/../../resources/sessiond-profiles.json"), &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  for (const QString& extension :
       {QStringLiteral("nup"), QStringLiteral("nsp"), QStringLiteral("xci"), QStringLiteral("nsz"),
        QStringLiteral("xcz"), QStringLiteral("nro")}) {
    // As seen with Lichii build 177: the AppImage runtime stays alive beside the emulator,
    // both carry the AppImage path and the game arguments, and the emulator is named
    // AppRun. Only the emulator's executable, inside the mount, is called lichii, and only
    // that process is the session.
    const QString game = QStringLiteral("/games/Kart World/games/MKW.") + extension;
    const QStringList arguments = {"/home/player/Applications/lichii.AppImage", "-f", "-g", game};
    const QVector<ProcessSnapshot> processes = {
        {.pid = 9,
         .procStart = 99,
         .comm = "lichii.AppImage",
         .arguments = arguments,
         .exePath = "/home/player/Applications/lichii.AppImage"},
        {.pid = 10,
         .procStart = 100,
         .comm = "AppRun",
         .arguments = arguments,
         .exePath = "/tmp/.mount_lichiiAbCdEf/usr/bin/lichii"},
        {.pid = 11, .procStart = 101, .comm = "rsync", .arguments = {"rsync", game}}};
    const auto matches = ProcessMatcher::match(processes, profiles);
    QCOMPARE(matches.size(), 1);
    QCOMPARE(matches.first().pid, qint64(10));
    QCOMPARE(matches.first().gamePath, game);
    QCOMPARE(matches.first().emulator, QString("Lichii"));
    // Lichii keeps its own play time, so the library is read again when a session ends.
    QCOMPARE(matches.first().rescanSource, QString("Lichii"));
  }
}

void CoreTests::sessionRecorderTracksExtendsAndClosesSessions() {
  const QString connection = QStringLiteral("test-recorder-sync");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));

    qint64 nowMs = 0;
    SessionRecorder recorder(database, [&nowMs] { return nowMs; });
    recorder.setFlushIntervalMs(60000);
    const QVector<ProcessSnapshot> processes = {
        {.pid = 10,
         .procStart = 100,
         .comm = QStringLiteral("Ryujinx"),
         .arguments = {QStringLiteral("Ryujinx"), QStringLiteral("/games/a.nsp")}},
        {.pid = 11,
         .procStart = 101,
         .comm = QStringLiteral("dolphin-emu"),
         .arguments = {QStringLiteral("dolphin-emu"), QStringLiteral("-e"),
                       QStringLiteral("/games/b.iso")}}};
    const ProcessProfileSet profiles = {
        .emulators = {{.name = QStringLiteral("Ryujinx"),
                       .binaries = {QStringLiteral("Ryujinx")},
                       .rescanSource = QStringLiteral("Ryujinx")},
                      {.name = QStringLiteral("Dolphin"),
                       .binaries = {QStringLiteral("dolphin-emu")}}},
        .romExtensions = {QStringLiteral("nsp"), QStringLiteral("iso")}};

    recorder.sync(ProcessMatcher::match(processes, profiles), 1000);
    QCOMPARE(recorder.activeCount(), 2);
    nowMs = 60000;
    recorder.sync(ProcessMatcher::match(processes, profiles), 1060);
    QCOMPARE(recorder.activeCount(), 2);
    nowMs = 120000;
    recorder.sync({}, 1120);
    QCOMPARE(recorder.activeCount(), 0);
    const QHash<QString, qint64> totals = SessionDatabase::trackedSecondsByPath(database);
    QCOMPARE(totals.value(QStringLiteral("/games/a.nsp")), qint64(120));
    QCOMPARE(totals.value(QStringLiteral("/games/b.iso")), qint64(120));
    const QHash<QString, qint64> lastPlayed = SessionDatabase::lastPlayedByPath(database);
    QCOMPARE(lastPlayed.value(QStringLiteral("/games/a.nsp")), qint64(1120));
    const QStringList rescans = recorder.takeRescanRequests();
    QCOMPARE(rescans, QStringList{QStringLiteral("Ryujinx")});
    QVERIFY(recorder.takeRescanRequests().isEmpty());
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::sessionRecorderSurvivesRestartsWithoutInventingTime() {
  const QString connection = QStringLiteral("test-recorder-recover");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));

    qint64 nowMs = 0;
    SessionRecorder recorder(database, [&nowMs] { return nowMs; });
    recorder.setFlushIntervalMs(1);
    recorder.sync({{.pid = 7,
                    .procStart = 70,
                    .emulator = QStringLiteral("Ryujinx"),
                    .rescanSource = QStringLiteral("Ryujinx"),
                    .gamePath = QStringLiteral("/games/a.nsp")}},
                  2000);
    nowMs = 30000;
    recorder.sync({{.pid = 7,
                    .procStart = 70,
                    .emulator = QStringLiteral("Ryujinx"),
                    .rescanSource = QStringLiteral("Ryujinx"),
                    .gamePath = QStringLiteral("/games/a.nsp")}},
                  2030);

    // A restart loses the in-memory state; the open session with no live process
    // behind it closes at its heartbeat, never at the current wall clock.
    SessionRecorder restarted(database, [&nowMs] { return nowMs; });
    restarted.recover(ProcFs::listProcesses(),
                      {.emulators = {{.name = QStringLiteral("Ryujinx"),
                                      .binaries = {QStringLiteral("Ryujinx")},
                                      .rescanSource = QStringLiteral("Ryujinx")}},
                       .romExtensions = {QStringLiteral("nsp")}},
                      9999);
    QCOMPARE(restarted.activeCount(), 0);
    const QVector<SessionDatabase::SessionRow> rows = SessionDatabase::openSessions(database);
    QCOMPARE(rows.size(), 0);
    const QHash<QString, qint64> totals = SessionDatabase::trackedSecondsByPath(database);
    QCOMPARE(totals.value(QStringLiteral("/games/a.nsp")), qint64(30));
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::sessionStoreMergesImportedAndTrackedPlaytime() {
  QTemporaryDir directory;
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  {
    PlaySessionStore store(path);
    store.observeImportedPlaytime(QStringLiteral("/games/a.nsp"), 3600);
    store.observeImportedPlaytime(QStringLiteral("/games/a.nsp"), 7200);
    QCOMPARE(PlaySessionStore::merge(7200, 3600, 1800), qint64(7200));
    QCOMPARE(PlaySessionStore::merge(3600, 3600, 1800), qint64(5400));
    QCOMPARE(store.displaySeconds(QStringLiteral("/games/a.nsp"), 7200), qint64(7200));
    QCOMPARE(store.displaySeconds(QStringLiteral("/games/missing.nsp"), 500), qint64(500));
    store.setEnabled(false);
    QCOMPARE(store.displaySeconds(QStringLiteral("/games/a.nsp"), 7200), qint64(7200));
  }
  {
    PlaySessionStore store(path);
    QCOMPARE(store.displaySeconds(QStringLiteral("/games/a.nsp"), 7200), qint64(7200));
    QCOMPARE(store.sessionLastPlayed(QStringLiteral("/games/a.nsp")), qint64(0));
  }
}

void CoreTests::sessionStoreListsBoundedPerGameHistory() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-session-history");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 first =
        SessionDatabase::beginSession(database, "/games/a.nsp", "Ryujinx", 1000, 1, 1);
    const qint64 second =
        SessionDatabase::beginSession(database, "/games/a.nsp", "Ryujinx", 2000, 2, 2);
    const qint64 linked =
        SessionDatabase::beginSession(database, "/games/b.iso", "PCSX2", 3000, 3, 3);
    const qint64 unrelated =
        SessionDatabase::beginSession(database, "/games/c.nes", "RetroArch", 4000, 4, 4);
    QVERIFY(SessionDatabase::endSession(database, first, 1060, 60));
    QVERIFY(SessionDatabase::endSession(database, second, 2120, 120));
    QVERIFY(SessionDatabase::updateProgress(database, linked, 30, 3030));
    QVERIFY(SessionDatabase::endSession(database, unrelated, 4060, 60));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);

  PlaySessionStore store(path);
  const QVariantList history =
      store.historyForPaths({"/games/a.nsp", "/games/b.iso", "/games/a.nsp"}, 2);
  QCOMPARE(history.size(), 2);
  const QVariantMap newest = history.at(0).toMap();
  QCOMPARE(newest.value("source").toString(), QStringLiteral("PCSX2"));
  QCOMPARE(newest.value("startedAt").toLongLong(), qint64(3000));
  QCOMPARE(newest.value("seconds").toLongLong(), qint64(30));
  QVERIFY(newest.value("active").toBool());
  const QVariantMap previous = history.at(1).toMap();
  QCOMPARE(previous.value("startedAt").toLongLong(), qint64(2000));
  QCOMPARE(previous.value("endedAt").toLongLong(), qint64(2120));
  QVERIFY(!previous.value("active").toBool());
  QCOMPARE(store.historyForPaths({"/games/a.nsp"}, 1).size(), 1);
  QVERIFY(store.historyForPaths({}, 8).isEmpty());
}

void CoreTests::sessionHistoryDeletesOnlyClosedSessionsOwnedByTheGame() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-session-delete");
  QString otherGameKey;
  QString liveGameKey;
  qint64 liveSessionId = 0;
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 first =
        SessionDatabase::beginSession(database, "/games/a.nsp", "Ryujinx", 1000, 1, 1);
    const qint64 second =
        SessionDatabase::beginSession(database, "/games/a.nsp", "Ryujinx", 2000, 2, 2);
    const qint64 other =
        SessionDatabase::beginSession(database, "/games/c.nes", "RetroArch", 3000, 3, 3);
    liveSessionId =
        SessionDatabase::beginSession(database, "/games/a.nsp", "Ryujinx", 4000, 4, 4);
    QVERIFY(first > 0 && second > 0 && other > 0 && liveSessionId > 0);
    QVERIFY(SessionDatabase::endSession(database, first, 1060, 60));
    QVERIFY(SessionDatabase::endSession(database, second, 2120, 120));
    QVERIFY(SessionDatabase::endSession(database, other, 3060, 60));
    // Imported playtime and its baseline must survive a deletion untouched.
    SessionDatabase::captureBaseline(database, "/games/a.nsp", 5000, 5000);
    // An empty key never matches a row.
    QVERIFY(SessionDatabase::sessionByKey(database, QString{}).id == 0);
    auto keyFor = [&database](qint64 id) {
      QSqlQuery query(database);
      query.prepare(QStringLiteral("SELECT session_key FROM play_sessions WHERE id = ?"));
      query.addBindValue(id);
      return query.exec() && query.next() ? query.value(0).toString() : QString{};
    };
    otherGameKey = keyFor(other);
    QVERIFY(!otherGameKey.isEmpty());
    liveGameKey = keyFor(liveSessionId);
    QVERIFY(!liveGameKey.isEmpty());
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }

  PlaySessionStore store(path);
  const QStringList paths{"/games/a.nsp"};
  // Imported time and the captured baseline together set the ceiling a deletion
  // can fall back to; recorded sessions can only add to it.
  QCOMPARE(store.displaySeconds("/games/a.nsp", 100), qint64(5000));
  const QVariantList before = store.historyForPaths(paths, 8);
  QCOMPARE(before.size(), 3);
  QCOMPARE(before.at(0).toMap().value("sessionKey").toString(), liveGameKey);
  QVERIFY(before.at(0).toMap().value("active").toBool());
  QVERIFY(!before.at(1).toMap().value("sessionKey").toString().isEmpty());

  // An empty or unknown key is refused, and so is a key that belongs to a
  // different game than the one this view is showing.
  QVERIFY(!store.deleteSession(QString{}, paths));
  QVERIFY(!store.deleteSession(QStringLiteral("not-a-session-key"), paths));
  QVERIFY(!store.deleteSession(otherGameKey, paths));
  QVERIFY(!store.deleteSession(liveGameKey, paths));
  QCOMPARE(store.historyForPaths(paths, 8).size(), 3);
  // A session the recorder is still tracking can never be deleted, so its row is
  // still there and still open.
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const SessionDatabase::SessionRow live = SessionDatabase::sessionByKey(database, liveGameKey);
    QVERIFY(live.id == liveSessionId);
    QCOMPARE(live.endedAt, qint64(0));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }

  // The closed session is removed, and only that one.
  const QString closedKey = before.at(1).toMap().value("sessionKey").toString();
  QVERIFY(store.deleteSession(closedKey, paths));
  QCOMPARE(store.historyForPaths(paths, 8).size(), 2);
  QCOMPARE(store.historyForPaths({"/games/c.nes"}, 8).size(), 1);

  // Deleting cannot invent playtime. The captured baseline was reduced by the
  // recorded time present when it was taken, so the total now falls back below
  // the imported figure rather than staying at it.
  const qint64 afterDelete = store.displaySeconds("/games/a.nsp", 100);
  QCOMPARE(afterDelete, qint64(4880));
  QVERIFY(afterDelete <= 5000);

  // Clearing the history removes the remaining closed session and leaves the
  // live one alone.
  QCOMPARE(store.deleteHistoryForPaths(paths), 1);
  const QVariantList after = store.historyForPaths(paths, 8);
  QCOMPARE(after.size(), 1);
  QCOMPARE(after.at(0).toMap().value("sessionKey").toString(), liveGameKey);
  QVERIFY(after.at(0).toMap().value("active").toBool());
  QCOMPARE(store.deleteHistoryForPaths(paths), 0);
  QCOMPARE(store.deleteHistoryForPaths({}), 0);
  QCOMPARE(store.historyForPaths({"/games/c.nes"}, 8).size(), 1);
}

void CoreTests::consoleFilterKeepsOtherSourcesOut() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  const QString chrono = directory.path() + QStringLiteral("/roms/Chrono Trigger.sfc");
  const QString mario = directory.path() + QStringLiteral("/roms/Super Mario World.sfc");
  const QString metroid = directory.path() + QStringLiteral("/roms/Metroid.nes");
  writeFile(chrono, "sfc");
  writeFile(mario, "sfc");
  writeFile(metroid, "nes");
  writeFile(root + QStringLiteral("/retroarch.cfg"),
            QStringLiteral("playlist_directory = \"%1/playlists\"\n").arg(root).toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - SNES.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Super Mario World","db_name":"Nintendo - SNES.lpl"},{"path":"%2","label":"Chrono Trigger","db_name":"Nintendo - SNES.lpl"}]})json")
                .arg(mario, chrono)
                .toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - NES.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Metroid","db_name":"Nintendo - NES.lpl"}]})json")
                .arg(metroid)
                .toUtf8());

  // A large non-RetroArch source stands in for Steam, Ryujinx, and friends.
  MockGameModel others(nullptr, 300);
  RetroArchGameModel roms(directory.path() + QStringLiteral("/omakade.sqlite3"));
  roms.refreshFromRoots({root});
  QCOMPARE(roms.rowCount(), 3);
  ConsolePortalModel portals;
  portals.addRomModel(&roms);
  QCOMPARE(portals.rowCount(), 2);

  UnifiedGameModel games;
  games.addSourceModel(&others);
  games.addSourceModel(&roms);
  games.addSourceModel(&portals);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setConsolePortalsEnabled(true);
  QCOMPARE(library.rowCount(), 302);

  const auto onlyRomsFor = [&library](const QString& system, int expected) {
    QCOMPARE(library.rowCount(), expected);
    QStringList titles;
    for (int row = 0; row < library.rowCount(); ++row) {
      const QVariantMap game = library.get(row);
      QCOMPARE(game.value(QStringLiteral("source")).toString(), QStringLiteral("RetroArch"));
      QCOMPARE(game.value(QStringLiteral("system")).toString(), system);
      QVERIFY(!game.value(QStringLiteral("isPortal")).toBool());
      titles.append(game.value(QStringLiteral("title")).toString());
    }
    QStringList sorted = titles;
    std::sort(sorted.begin(), sorted.end(), [](const QString& a, const QString& b) {
      return a.localeAwareCompare(b) < 0;
    });
    QCOMPARE(titles, sorted);
  };

  library.setConsoleFilter(QStringLiteral("snes"));
  onlyRomsFor(QStringLiteral("snes"), 2);
  library.setConsoleFilter(QStringLiteral("nes"));
  onlyRomsFor(QStringLiteral("nes"), 1);
  library.setConsoleFilter({});
  QCOMPARE(library.rowCount(), 302);
  library.setConsoleFilter(QStringLiteral("snes"));
  onlyRomsFor(QStringLiteral("snes"), 2);

  // Picking a source chip leaves the console and never mixes the two views.
  library.setSourceFilter(QStringLiteral("Demo"));
  QVERIFY(library.consoleFilter().isEmpty());
  QCOMPARE(library.rowCount(), 300);
  library.setSourceFilter({});
  library.setConsoleFilter(QStringLiteral("snes"));
  onlyRomsFor(QStringLiteral("snes"), 2);

  // A search inside a console stays inside the console.
  library.setSearchText(QStringLiteral("Mario"));
  onlyRomsFor(QStringLiteral("snes"), 1);
  library.setSearchText({});
  onlyRomsFor(QStringLiteral("snes"), 2);

  // Scans and cover updates finishing while a console is open must not leak
  // other sources back in: the unified model resets, the proxy re-filters.
  roms.refreshFromRoots({root});
  onlyRomsFor(QStringLiteral("snes"), 2);
  others.toggleFavorite(0);
  onlyRomsFor(QStringLiteral("snes"), 2);
  games.setSourceEnabled(QStringLiteral("Demo"), false);
  onlyRomsFor(QStringLiteral("snes"), 2);
  games.setSourceEnabled(QStringLiteral("Demo"), true);
  onlyRomsFor(QStringLiteral("snes"), 2);

  // Flattening portals shows everything as first-class tiles again.
  library.setConsolePortalsEnabled(false);
  QVERIFY(library.consoleFilter().isEmpty());
  QCOMPARE(library.rowCount(), 303);
  library.setConsolePortalsEnabled(true);
  QCOMPARE(library.rowCount(), 302);
}

// Diagnostics against real dumps on this machine. Skipped unless the
// OMAKADE_PROBE_SWITCH (NSP/XCI) or OMAKADE_PROBE_WUA (.wua) variables are set.
void CoreTests::probeEmbeddedArtwork() {
  const QString rom = qEnvironmentVariable("OMAKADE_PROBE_SWITCH");
  const QString wua = qEnvironmentVariable("OMAKADE_PROBE_WUA");
  if (qEnvironmentVariableIsSet("OMAKADE_PROBE_SCANNERS")) {
    for (const RyujinxGameRecord& game : RyujinxScanner::scan(RyujinxScanner::discoverRoots()).games)
      qWarning().noquote() << QStringLiteral("RYUJINX %1 | %2 | %3").arg(game.titleId, game.title, game.coverPath);
    for (const CemuGameRecord& game : CemuScanner::scan(CemuScanner::discoverRoots()).games)
      qWarning().noquote() << QStringLiteral("CEMU %1 | %2 | %3").arg(game.titleId, game.title, game.coverPath);
    const DolphinScanResult dolphin = DolphinScanner::scan(DolphinScanner::discoverRoots(), {}, true);
    qWarning().noquote() << QStringLiteral("DOLPHIN installed=%1 roots=%2 folders=%3").arg(DolphinScanner::dolphinInstalled()).arg(dolphin.roots.join(",")).arg(dolphin.folders.join(","));
    for (const DolphinGameRecord& game : dolphin.games)
      qWarning().noquote() << QStringLiteral("DOLPHIN %1 | %2 | %3 | %4 | cover=%5").arg(game.discId, game.title, game.platform, game.path, game.coverPath);
    for (const RomFolder& folder : RomFolderScanner::discoverAutoFolders())
      qWarning().noquote() << QStringLiteral("ROMFOLDER %1 -> %2").arg(folder.path, folder.system);
    return;
  }
  if (rom.isEmpty() && wua.isEmpty()) QSKIP("set OMAKADE_PROBE_SWITCH or OMAKADE_PROBE_WUA");
  for (const QString& path : rom.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
    QElapsedTimer timer; timer.start();
    const SwitchTitleInfo info = SwitchTitleReader::read(path);
    qWarning().noquote() << QStringLiteral("SWITCH %1 | id=%2 | title=%3 | icon=%4 bytes | %5 | %6 ms")
        .arg(QFileInfo(path).fileName(), info.titleId, info.title).arg(info.icon.size()).arg(info.failure).arg(timer.elapsed());
    for (const QString& note : info.notes) qWarning().noquote() << "   " << note;
    if (info.hasIcon()) {
      QImage image = QImage::fromData(info.icon);
      qWarning().noquote() << QStringLiteral("   decoded %1x%2").arg(image.width()).arg(image.height());
    }
  }
  if (!wua.isEmpty()) {
    QElapsedTimer timer; timer.start();
    auto reader = ZArchiveReader::open(wua);
    if (!reader) { qWarning() << "WUA: could not open"; return; }
    for (const QString& name : reader->list(QString{})) {
      qWarning().noquote() << QStringLiteral("WUA root: %1 (dir=%2)").arg(name).arg(reader->isDirectory(name));
      const QByteArray icon = reader->readFile(name + QStringLiteral("/meta/iconTex.tga"), 4 * 1024 * 1024);
      const QByteArray meta = reader->readFile(name + QStringLiteral("/meta/meta.xml"), 1024 * 1024);
      const QImage image = decodeTgaImage(icon);
      qWarning().noquote() << QStringLiteral("   tga header %1").arg(QString::fromLatin1(icon.left(18).toHex(' ')));
      qWarning().noquote() << QStringLiteral("   iconTex=%1 bytes decoded %2x%3, meta.xml=%4 bytes, longname=%5")
          .arg(icon.size()).arg(image.width()).arg(image.height()).arg(meta.size())
          .arg(QString::fromUtf8(meta).section("<longname_en", 1, 1).section('>', 1, 1).section('<', 0, 0));
    }
    qWarning().noquote() << QStringLiteral("   %1 ms").arg(timer.elapsed());
  }
}

// Diagnostics against a real recorder database on this machine. Skipped unless
// OMAKADE_PROBE_NOWPLAYING names one. Used by the live window-title acceptance
// run to prove the app-side store lists a title-attributed session and withholds
// a stop control it cannot justify.
void CoreTests::probeNowPlayingStore() {
  const QString database = qEnvironmentVariable("OMAKADE_PROBE_NOWPLAYING");
  if (database.isEmpty()) {
    QSKIP("set OMAKADE_PROBE_NOWPLAYING to a recorder database path");
  }
  PlaySessionStore store(database);
  const QVariantList rows = store.nowPlaying();
  qWarning().noquote() << QStringLiteral("NOWPLAYING rows=%1").arg(rows.size());
  for (const QVariant& row : rows) {
    const QVariantMap entry = row.toMap();
    qWarning().noquote() << QStringLiteral("NOWPLAYING %1 | source=%2 | procStart=%3 | "
                                           "stoppable=%4 | name=%5")
                                .arg(entry.value(QStringLiteral("path")).toString(),
                                     entry.value(QStringLiteral("source")).toString())
                                .arg(entry.value(QStringLiteral("procStart")).toLongLong())
                                .arg(entry.value(QStringLiteral("stoppable")).toBool())
                                .arg(entry.value(QStringLiteral("name")).toString());
  }
  for (const QVariant& row : rows) {
    const QVariantMap entry = row.toMap();
    if (entry.value(QStringLiteral("path")).toString() !=
        QStringLiteral("/games/ps2/Dragon Quest VIII.iso")) {
      continue;
    }
    if (entry.value(QStringLiteral("stoppable")).toBool() ||
        entry.value(QStringLiteral("procStart")).toLongLong() > 0) {
      qWarning().noquote() << "NOWPLAYING FAIL: a title-attributed session must not be stoppable";
      QFAIL("a title-attributed session offered a stop control");
    }
  }
}

namespace {
QByteArray le32(quint32 value) { QByteArray b(4, '\0'); qToLittleEndian(value, b.data()); return b; }
QByteArray le64(quint64 value) { QByteArray b(8, '\0'); qToLittleEndian(value, b.data()); return b; }
QByteArray be32(quint32 value) { QByteArray b(4, '\0'); qToBigEndian(value, b.data()); return b; }
QByteArray be64(quint64 value) { QByteArray b(8, '\0'); qToBigEndian(value, b.data()); return b; }
QByteArray padded(QByteArray bytes, qsizetype alignment) {
  while (bytes.size() % alignment != 0) bytes.append('\0');
  return bytes;
}
QByteArray randomBytes(int count) {
  QByteArray bytes(count, '\0');
  for (char& byte : bytes) byte = static_cast<char>(QRandomGenerator::global()->bounded(256));
  return bytes;
}
QByteArray smallJpeg() {
  QImage image(48, 48, QImage::Format_RGB32);
  image.fill(Qt::magenta);
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "JPEG");
  return bytes;
}
}  // namespace

// Builds an NSP the way the console tools lay one out: a PFS0 holding one
// control NCA whose header is XTS-encrypted with a header key and whose RomFS
// section is CTR-encrypted with a key-area key, all generated for this test.
void CoreTests::switchTitleReaderReadsSyntheticDump() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  const QByteArray headerKey = randomBytes(32);
  const QByteArray keyAreaKey = randomBytes(16);
  const QByteArray ctrKey = randomBytes(16);
  const QByteArray sectionCtr = randomBytes(8);
  const QString keysPath = temp.filePath("prod.keys");
  writeFile(keysPath, QStringLiteral("header_key = %1\nkey_area_key_application_00 = %2\n")
                          .arg(QString::fromLatin1(headerKey.toHex()), QString::fromLatin1(keyAreaKey.toHex()))
                          .toUtf8());

  // RomFS with control.nacp and one icon in the root directory.
  const QByteArray icon = smallJpeg();
  QByteArray nacp(0x4000, '\0');
  const QByteArray name = QStringLiteral("Synthetic Adventure").toUtf8();
  nacp.replace(0, name.size(), name);
  nacp.replace(0x3038, 8, le64(0x0100ABCDEF123000ULL));
  QByteArray fileData = padded(nacp, 0x10) + padded(icon, 0x10);
  QByteArray fileTable;
  const auto fileEntry = [&](const QByteArray& entryName, quint64 offset, quint64 size, quint32 sibling) {
    QByteArray entry = le32(0) + le32(sibling) + le64(offset) + le64(size) + le32(0xFFFFFFFF) + le32(entryName.size());
    entry += padded(entryName, 4);
    return entry;
  };
  const QByteArray first = fileEntry("control.nacp", 0, nacp.size(), 0);
  fileTable += fileEntry("control.nacp", 0, nacp.size(), first.size());
  fileTable += fileEntry("icon_AmericanEnglish.dat", padded(nacp, 0x10).size(), icon.size(), 0xFFFFFFFF);
  const QByteArray dirTable = le32(0) + le32(0xFFFFFFFF) + le32(0) + le32(0xFFFFFFFF) + le32(0xFFFFFFFF) + le32(0);
  const quint64 dirHashOffset = 0x50;
  const quint64 dirTableOffset = dirHashOffset + 0x10;
  const quint64 fileHashOffset = dirTableOffset + dirTable.size();
  const quint64 fileTableOffset = fileHashOffset + 0x10;
  const quint64 dataOffset = (fileTableOffset + fileTable.size() + 0xF) & ~quint64(0xF);
  QByteArray romfs = le64(0x50) + le64(dirHashOffset) + le64(0x10) + le64(dirTableOffset) + le64(dirTable.size()) +
                     le64(fileHashOffset) + le64(0x10) + le64(fileTableOffset) + le64(fileTable.size()) + le64(dataOffset);
  romfs += QByteArray(0x10, '\xFF') + dirTable + QByteArray(0x10, '\xFF') + fileTable;
  romfs = padded(romfs, 0x10) + fileData;
  QCOMPARE(static_cast<quint64>(romfs.indexOf(fileData)), dataOffset);
  romfs = padded(romfs, 0x200);

  // Plain NCA header, then encrypt the key area and the header itself.
  QByteArray header(0xC00, '\0');
  header.replace(0x200, 4, "NCA3");
  header[0x205] = 2;  // control
  header.replace(0x240, 4, le32(6));
  header.replace(0x244, 4, le32(6 + romfs.size() / 0x200));
  QByteArray keyArea(0x40, '\0');
  keyArea.replace(0x20, 16, ctrKey);
  header.replace(0x300, 0x40, SwitchCrypto::ecb(keyAreaKey, keyArea, true));
  header[0x400 + 2] = 0;  // RomFS
  header[0x400 + 3] = 3;
  header[0x400 + 4] = 3;  // CTR
  header.replace(0x408, 4, "IVFC");
  header.replace(0x400 + 0x90, 8, le64(0));
  header.replace(0x540, 8, sectionCtr);
  const QByteArray encryptedHeader = SwitchCrypto::xtsSectors(headerKey, header, 0, true);
  QCOMPARE(encryptedHeader.size(), 0xC00);
  QCOMPARE(SwitchCrypto::xtsSectors(headerKey, encryptedHeader, 0, false), header);
  QByteArray iv(16, '\0');
  for (int index = 0; index < 8; ++index) iv[index] = sectionCtr.at(7 - index);
  qToBigEndian<quint64>(0xC00 >> 4, iv.data() + 8);
  const QByteArray nca = encryptedHeader + SwitchCrypto::ctr(ctrKey, iv, romfs);

  // PFS0 container.
  const QByteArray ncaName = QByteArray("control.nca") + '\0';
  const QByteArray strings = padded(ncaName, 0x20);
  const QByteArray nsp = QByteArray("PFS0") + le32(1) + le32(strings.size()) + le32(0) + le64(0) + le64(nca.size()) +
                         le32(0) + le32(0) + strings + nca;
  const QString nspPath = temp.filePath("game.nsp");
  writeFile(nspPath, nsp);

  const SwitchTitleInfo info = SwitchTitleReader::read(nspPath, {keysPath}, {});
  QVERIFY2(info.failure.isEmpty(), qPrintable(info.failure + " " + info.notes.join(" | ")));
  QCOMPARE(info.title, QStringLiteral("Synthetic Adventure"));
  QCOMPARE(info.titleId, QStringLiteral("0100ABCDEF123000"));
  QCOMPARE(info.icon, icon);

  // The cache writes the icon once and reuses it.
  const QString cacheRoot = temp.filePath("cache");
  QVERIFY(QFileInfo::exists(SwitchTitleReader::cachedIcon(nspPath, info.titleId, cacheRoot, nullptr)) == false);
  const SwitchTitleInfo unreadable = SwitchTitleReader::read(nspPath, {temp.filePath("missing.keys")}, {});
  QVERIFY(!unreadable.hasIcon());
  QVERIFY(unreadable.failure.contains(QStringLiteral("prod.keys")));
  const SwitchTitleInfo wrongKeys = SwitchTitleReader::read(
      nspPath, {[&] {
        const QString path = temp.filePath("wrong.keys");
        writeFile(path, QStringLiteral("header_key = %1\n").arg(QString::fromLatin1(randomBytes(32).toHex())).toUtf8());
        return path;
      }()}, {});
  QVERIFY(!wrongKeys.hasIcon());
  // An unavailable crypto provider must fail the lookup without reading an
  // empty header. Restore provider selection before making test assertions.
  const int restricted = EVP_set_default_properties(nullptr, "provider=omakade-test-unavailable");
  const SwitchTitleInfo rejectedKey = SwitchTitleReader::read(nspPath, {keysPath}, {});
  const int restored = EVP_set_default_properties(nullptr, "");
  QCOMPARE(restricted, 1);
  QCOMPARE(restored, 1);
  QVERIFY(!rejectedKey.hasIcon());
  QVERIFY(!rejectedKey.failure.isEmpty());
  QVERIFY(rejectedKey.notes.contains(QStringLiteral("control.nca: header decryption failed")));
}

void CoreTests::zarchiveReaderAndTgaDecodeSyntheticArchive() {
  QTemporaryDir temp;
  QVERIFY(temp.isValid());
  // A 2x2 bottom-left origin 32-bit TGA: red, green / blue, white.
  QByteArray tga(18, '\0');
  tga[2] = 2;
  tga[12] = 2;
  tga[14] = 2;
  tga[16] = 32;
  tga[17] = 8;
  const auto bgra = [](int r, int g, int b, int a) { return QByteArray().append(char(b)).append(char(g)).append(char(r)).append(char(a)); };
  tga += bgra(0, 0, 255, 255) + bgra(255, 255, 255, 255);  // bottom row first
  tga += bgra(255, 0, 0, 255) + bgra(0, 255, 0, 255);
  tga += QByteArray("TRUEVISION-XFILE.\0", 18);
  const QImage decoded = decodeTgaImage(tga);
  QCOMPARE(decoded.size(), QSize(2, 2));
  QCOMPARE(decoded.pixel(0, 0), qRgb(255, 0, 0));
  QCOMPARE(decoded.pixel(1, 0), qRgb(0, 255, 0));
  QCOMPARE(decoded.pixel(0, 1), qRgb(0, 0, 255));
  QCOMPARE(decoded.pixel(1, 1), qRgb(255, 255, 255));

  // Archive: /00050000ABCDEF12_v0/meta/{iconTex.tga, meta.xml} stored in raw
  // 64 KiB blocks, with the footer the ZArchive tools write.
  const QByteArray metaXml = QByteArrayLiteral("<menu><longname_en>Synthetic\nTitle</longname_en></menu>");
  QByteArray stream = tga + metaXml;
  const qsizetype block = 64 * 1024;
  stream = padded(stream, block);
  const int blockCount = stream.size() / block;
  QByteArray records = be64(0);
  for (int index = 0; index < 16; ++index) records += QByteArray(2, index < blockCount ? '\xFF' : '\0');
  QByteArray names;
  const auto addName = [&names](const QByteArray& value) {
    const quint32 offset = names.size();
    names.append(static_cast<char>(value.size()));
    names += value;
    return offset;
  };
  const quint32 rootName = addName("");
  const quint32 titleName = addName("00050000ABCDEF12_v0");
  const quint32 metaName = addName("meta");
  const quint32 iconName = addName("iconTex.tga");
  const quint32 xmlName = addName("meta.xml");
  const auto dirNode = [](quint32 nameOffset, quint32 first, quint32 count) {
    return be32(nameOffset) + be32(first) + be32(count) + be32(0);
  };
  const auto fileNode = [](quint32 nameOffset, quint64 offset, quint64 size) {
    return be32(0x80000000u | nameOffset) + be32(quint32(offset)) + be32(quint32(size)) +
           be32(quint32((offset >> 32) & 0xFFFF) | quint32((size >> 16) & 0xFFFF0000));
  };
  QByteArray tree = dirNode(rootName, 1, 1) + dirNode(titleName, 2, 1) + dirNode(metaName, 3, 2) +
                    fileNode(iconName, 0, tga.size()) + fileNode(xmlName, tga.size(), metaXml.size());
  QByteArray archive = stream + records + names + tree;
  const quint64 recordsOffset = stream.size();
  const quint64 namesOffset = recordsOffset + records.size();
  const quint64 treeOffset = namesOffset + names.size();
  QByteArray footer = be64(0) + be64(stream.size()) + be64(recordsOffset) + be64(records.size()) + be64(namesOffset) +
                      be64(names.size()) + be64(treeOffset) + be64(tree.size()) + be64(0) + be64(0) + be64(0) + be64(0);
  footer += QByteArray(32, '\0');
  footer += be64(archive.size() + footer.size() + 8 + 4 + 4 + 32 - 32);
  footer += be32(0x61bf3a01) + be32(0x169f52d6);
  archive += footer;
  // Fix the total size now that the footer length is known.
  archive.replace(archive.size() - 16, 8, be64(archive.size()));
  const QString path = temp.filePath("game.wua");
  writeFile(path, archive);

  auto reader = ZArchiveReader::open(path);
  QVERIFY(reader != nullptr);
  QCOMPARE(reader->list(QString{}), QStringList{QStringLiteral("00050000ABCDEF12_v0")});
  QVERIFY(reader->isDirectory(QStringLiteral("00050000abcdef12_v0/META")));
  QCOMPARE(reader->readFile(QStringLiteral("00050000ABCDEF12_v0/meta/iconTex.tga"), 1024 * 1024), tga);
  QCOMPARE(reader->readFile(QStringLiteral("00050000ABCDEF12_v0/meta/meta.xml"), 1024 * 1024), metaXml);
  QVERIFY(reader->readFile(QStringLiteral("00050000ABCDEF12_v0/meta/missing"), 1024).isEmpty());
  QVERIFY(reader->readFile(QStringLiteral("00050000ABCDEF12_v0/meta/meta.xml"), 4).isEmpty());
  QVERIFY(ZArchiveReader::open(temp.filePath("prod.keys")) == nullptr);

  // The Cemu scanner reads the same archive: title id and name from the
  // archive, icon converted to PNG in the cache. Test mode keeps that cache
  // out of the real one.
  QStandardPaths::setTestModeEnabled(true);
  const auto restoreCache = qScopeGuard([] { QStandardPaths::setTestModeEnabled(false); });
  const QString cemuRoot = temp.filePath("cemu");
  writeFile(cemuRoot + QStringLiteral("/settings.xml"),
            QStringLiteral("<content><GamePaths><Entry>%1</Entry></GamePaths></content>").arg(temp.path()).toUtf8());
  const CemuScanResult scan = CemuScanner::scan({cemuRoot});
  QCOMPARE(scan.games.size(), 1);
  QCOMPARE(scan.games.first().titleId, QStringLiteral("00050000ABCDEF12"));
  QCOMPARE(scan.games.first().title, QStringLiteral("Synthetic - Title"));
  QVERIFY2(scan.games.first().coverPath.endsWith(QStringLiteral("/wiiu/00050000ABCDEF12.png")), qPrintable(scan.games.first().coverPath));
  QCOMPARE(QImage(scan.games.first().coverPath).size(), QSize(2, 2));
}

namespace {
QByteArray discHeaderBytes(const QByteArray& id, const QByteArray& internalName, bool wii) {
  QByteArray header(0x80, '\0');
  header.replace(0, id.size(), id);
  if (wii) {
    header.replace(0x18, 4, QByteArray("\x5D\x1C\x9E\xA3", 4));
  } else {
    header.replace(0x1C, 4, QByteArray("\xC2\x33\x9F\x3D", 4));
  }
  header.replace(0x20, internalName.size(), internalName);
  return header;
}

QByteArray rvzBytes(const QByteArray& id, const QByteArray& internalName, bool wii) {
  QByteArray file(0x48, '\0');
  file.replace(0, 4, "RVZ\x01");
  QByteArray header2(0x10, '\0');
  header2[3] = wii ? 2 : 1;
  file += header2 + discHeaderBytes(id, internalName, wii);
  file += QByteArray(0x100, '\0');
  return file;
}

void createDolphinFixture(const QString& root, const QString& games) {
  writeFile(root + QStringLiteral("/Dolphin.ini"),
            QStringLiteral("[General]\nISOPaths = 1\nISOPath0 = %1\nRecursiveISOPaths = True\n").arg(games).toUtf8());
  writeFile(games + QStringLiteral("/Legend of Zelda, The - The Wind Waker (USA).rvz"),
            rvzBytes("GZLE01", "ZELDA WIND WAKER", false));
  writeFile(games + QStringLiteral("/Legend of Zelda, The - The Wind Waker (USA).png"), "cover");
  writeFile(games + QStringLiteral("/nested/Mario Kart Wii (USA).wbfs"),
            QByteArray("WBFS") + QByteArray(0x1FC, '\0') + discHeaderBytes("RMCE01", "MARIO KART WII", true));
  writeFile(games + QStringLiteral("/Plain Disc (USA).iso"), discHeaderBytes("GPLE01", "PLAIN DISC", false) + QByteArray(0x100, '\0'));
  writeFile(games + QStringLiteral("/notes.txt"), "not a game");
}
}  // namespace

void CoreTests::dolphinScannerReadsDiscHeadersAndLaunches() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/dolphin-emu");
  const QString games = directory.path() + QStringLiteral("/GameCube");
  createDolphinFixture(root, games);

  const DolphinScanResult result = DolphinScanner::scan({root});
  QVERIFY2(!result.incomplete, qPrintable(result.warnings.join(" | ")));
  QCOMPARE(result.roots, QStringList({root}));
  QCOMPARE(result.games.size(), 3);
  QMap<QString, DolphinGameRecord> byId;
  for (const DolphinGameRecord& game : result.games) byId.insert(game.discId, game);
  QCOMPARE(byId.value("GZLE01").title, QStringLiteral("The Legend of Zelda - The Wind Waker"));
  QCOMPARE(byId.value("GZLE01").platform, QStringLiteral("GameCube"));
  QVERIFY(byId.value("GZLE01").coverPath.endsWith(QStringLiteral(".png")));
  QCOMPARE(byId.value("RMCE01").title, QStringLiteral("Mario Kart Wii"));
  QCOMPARE(byId.value("RMCE01").platform, QStringLiteral("Wii"));
  QCOMPARE(byId.value("GPLE01").platform, QStringLiteral("GameCube"));
  QVERIFY(byId.value("GPLE01").coverPath.isEmpty());

  // Explicit folders work without any Dolphin configuration.
  const DolphinScanResult direct = DolphinScanner::scan({}, {games});
  QCOMPARE(direct.games.size(), 3);
  QVERIFY(direct.roots.isEmpty());

  QCOMPARE(DolphinGameModel::gameTdbCoverUrl(QStringLiteral("GZLE01")), QStringLiteral("https://art.gametdb.com/wii/cover/US/GZLE01.png"));
  QCOMPARE(DolphinGameModel::gameTdbCoverUrl(QStringLiteral("GZLP01")), QStringLiteral("https://art.gametdb.com/wii/cover/EN/GZLP01.png"));
  QCOMPARE(DolphinGameModel::gameTdbCoverUrl(QStringLiteral("GZLJ01")), QStringLiteral("https://art.gametdb.com/wii/cover/JA/GZLJ01.png"));
  QVERIFY(DolphinGameModel::gameTdbCoverUrl(QStringLiteral("../x")).isEmpty());

  const LaunchCommand native = GameLauncher::dolphinCommand(byId.value("GZLE01").path, QStringLiteral("dolphin-emu"), false);
  QCOMPARE(native.program, QStringLiteral("dolphin-emu"));
  QCOMPARE(native.arguments, (QStringList{QStringLiteral("-C"), QStringLiteral("Dolphin.Display.Fullscreen=True"),
                        QStringLiteral("-b"), QStringLiteral("-e"), byId.value("GZLE01").path}));
  const LaunchCommand flatpak = GameLauncher::dolphinCommand(QStringLiteral("path:") + byId.value("RMCE01").path, QString{}, true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.first(), QStringLiteral("run"));
  QCOMPARE(flatpak.arguments.last(), byId.value("RMCE01").path);
  QVERIFY(!GameLauncher::dolphinCommand(games + QStringLiteral("/notes.txt"), QStringLiteral("dolphin-emu"), false).isValid());
  QVERIFY(!GameLauncher::dolphinCommand(QStringLiteral("relative.rvz"), QStringLiteral("dolphin-emu"), false).isValid());
}

void CoreTests::dolphinModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/dolphin-emu");
  const QString games = directory.path() + QStringLiteral("/GameCube");
  createDolphinFixture(root, games);
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  {
    DolphinGameModel model(database);
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 3);
    model.toggleFavorite(0);
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 3);
    QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
    QCOMPARE(model.data(model.index(0), GameRoles::Source).toString(), QStringLiteral("Dolphin"));
    QVERIFY(model.data(model.index(0), GameRoles::Subtitle).toString().startsWith(QStringLiteral("Dolphin · ")));
    QVERIFY(!model.data(model.index(0), GameRoles::LaunchTarget).toString().isEmpty());
  }
  DolphinGameModel reloaded(database);
  QCOMPARE(reloaded.rowCount(), 3);
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
  // A rejected configuration must not look like an intentionally empty library.
  writeFile(root + QStringLiteral("/Dolphin.ini"), QByteArray(4 * 1024 * 1024 + 1, 'x'));
  reloaded.refreshFromRoots({root});
  QCOMPARE(reloaded.rowCount(), 3);
  QVERIFY(reloaded.data(reloaded.index(0), GameRoles::Favorite).toBool());
  QVERIFY(reloaded.statusText().contains(QStringLiteral("interrupted")));
  createDolphinFixture(root, games);
  // A scan that cannot read its folder keeps the cached library.
  QVERIFY(QDir(games).removeRecursively());
  reloaded.refreshFromRoots({root});
  QCOMPARE(reloaded.rowCount(), 3);
  QVERIFY(reloaded.statusText().contains(QStringLiteral("interrupted")));
  writeFile(root + QStringLiteral("/Dolphin.ini"), "[General]\nISOPaths = 0\n");
  reloaded.refreshFromRoots({root});
  QCOMPARE(reloaded.rowCount(), 0);
}

void CoreTests::dreamcastFoldersBecomeAPortal() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString folder = directory.path() + QStringLiteral("/Dreamcast");
  writeFile(folder + QStringLiteral("/Crazy Taxi (USA)/Crazy Taxi (USA).gdi"), "gdi");
  writeFile(folder + QStringLiteral("/Crazy Taxi (USA)/track01.bin"), "bin");
  writeFile(folder + QStringLiteral("/Crazy Taxi (USA)/track02.raw"), "raw");
  writeFile(folder + QStringLiteral("/Jet Grind Radio (USA)/Jet Grind Radio (USA).gdi"), "gdi");
  writeFile(folder + QStringLiteral("/Jet Grind Radio (USA)/track03.bin"), "bin");
  RetroArchGameModel roms(directory.path() + QStringLiteral("/omakade.sqlite3"));
  roms.refreshFromSources({}, {folder + QStringLiteral("|dreamcast")});
  QCOMPARE(roms.rowCount(), 2);
  QCOMPARE(roms.data(roms.index(0), GameRoles::System).toString(), QStringLiteral("dreamcast"));
  QCOMPARE(roms.data(roms.index(0), GameRoles::Title).toString(), QStringLiteral("Crazy Taxi"));
  ConsolePortalModel portals;
  portals.addRomModel(&roms);
  QCOMPARE(portals.rowCount(), 1);
  QCOMPARE(portals.data(portals.index(0), GameRoles::Title).toString(), QStringLiteral("Sega Dreamcast"));
  QVERIFY(!ConsoleCatalog::isDedicatedSource(QStringLiteral("dreamcast")));
  QVERIFY(ConsoleCatalog::isDedicatedSource(QStringLiteral("gamecube")));
  // No playlist core: the Flycast core hosts the game, with RetroArch's menu never shown.
  QVERIFY(roms.data(roms.index(0), GameRoles::LaunchTarget).toString().isEmpty());  // no playlist core
  const LaunchCommand command = GameLauncher::resolvedCartridgeCommand(
      roms.data(roms.index(0), GameRoles::InstallPath).toString(), QString{}, false, false, QString{},
      QStringLiteral("/usr/lib/libretro/flycast_libretro.so"));
  QCOMPARE(command.program, QStringLiteral("retroarch"));
  QCOMPARE(command.arguments.at(2), QStringLiteral("/usr/lib/libretro/flycast_libretro.so"));
}

void CoreTests::consoleLayoutsPinAndExpand() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  // Three SNES carts, one N64 cart, two GameCube discs, and a large "PC" source.
  const QString roms = directory.path() + QStringLiteral("/roms");
  for (const QString& name : {QStringLiteral("snes/A.sfc"), QStringLiteral("snes/B.sfc"), QStringLiteral("snes/C.sfc"),
                              QStringLiteral("n64/Mario.z64")}) {
    writeFile(roms + QLatin1Char('/') + name, "rom");
  }
  const QString dolphinRoot = directory.path() + QStringLiteral("/dolphin-emu");
  const QString discs = directory.path() + QStringLiteral("/GameCube");
  createDolphinFixture(dolphinRoot, discs);
  QVERIFY(QFile::remove(discs + QStringLiteral("/nested/Mario Kart Wii (USA).wbfs")));
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  MockGameModel pc(nullptr, 50);
  RetroArchGameModel carts(database);
  carts.refreshFromSources({}, {roms + QStringLiteral("/snes|snes"), roms + QStringLiteral("/n64|n64")});
  QCOMPARE(carts.rowCount(), 4);
  DolphinGameModel cubes(database);
  cubes.refreshFromRoots({dolphinRoot});
  QCOMPARE(cubes.rowCount(), 2);

  ConsolePortalModel portals;
  portals.addRomModel(&carts);
  portals.addRomModel(&cubes);
  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  QCOMPARE(settings.consoleLayout(QStringLiteral("snes")), QStringLiteral("follow"));
  QCOMPARE(settings.consoleLayout(QStringLiteral("gamecube")), QStringLiteral("follow"));
  portals.setCardSystems(settings.cardSystems());
  QCOMPARE(portals.rowCount(), 3);  // snes, n64, gamecube

  UnifiedGameModel games(database);
  games.addSourceModel(&pc);
  games.addSourceModel(&carts);
  games.addSourceModel(&cubes);
  games.addSourceModel(&portals);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setConsolePortalsEnabled(true);
  library.setCardSystems(settings.cardSystems());
  const auto count = [&library](const QString& source) {
    int total = 0;
    for (int row = 0; row < library.rowCount(); ++row)
      if (library.get(row).value("source").toString() == source && !library.get(row).value("isPortal").toBool()) ++total;
    return total;
  };
  const auto portalCount = [&library] {
    int total = 0;
    for (int row = 0; row < library.rowCount(); ++row) total += library.get(row).value("isPortal").toBool();
    return total;
  };
  QCOMPARE(library.rowCount(), 50 + 3);  // PC games and all three consoles
  QCOMPARE(count("Dolphin"), 0);

  // GameCube moves behind a card; the card is built from Dolphin games and carries that source.
  settings.setConsoleLayout(QStringLiteral("gamecube"), QStringLiteral("card"));
  portals.setCardSystems(settings.cardSystems());
  library.setCardSystems(settings.cardSystems());
  QCOMPARE(portals.rowCount(), 3);
  QCOMPARE(count("Dolphin"), 0);
  QCOMPARE(portalCount(), 3);
  AppSettings reloaded(directory.path() + QStringLiteral("/config.toml"));
  QCOMPARE(reloaded.consoleLayout(QStringLiteral("gamecube")), QStringLiteral("card"));
  QCOMPARE(reloaded.consoleLayouts(), QStringList{QStringLiteral("gamecube=card")});
  settings.setConsoleLayout(QStringLiteral("gamecube"), QStringLiteral("library"));
  QCOMPARE(settings.consoleLayouts(), QStringList{QStringLiteral("gamecube=library")});
  settings.setConsoleLayout(QStringLiteral("gamecube"), QStringLiteral("card"));

  // A single pinned game holds a library spot while its system stays a card.
  library.setConsoleFilter(QStringLiteral("gamecube"));
  QCOMPARE(library.rowCount(), 2);
  const int zelda = library.indexOf(QStringLiteral("Dolphin"), QString{}, QStringLiteral("GZLE01"));
  QVERIFY(zelda >= 0);
  QVERIFY(library.setPinned(zelda, true));
  library.setConsoleFilter({});
  QCOMPARE(count("Dolphin"), 1);
  QCOMPARE(portalCount(), 3);
  QVERIFY(library.get(library.indexOf(QStringLiteral("Dolphin"), QString{}, QStringLiteral("GZLE01"))).value("pinned").toBool());
  UnifiedGameModel reopened(database);
  reopened.addSourceModel(&cubes);
  QVERIFY(reopened.data(reopened.index(0), GameRoles::Pinned).toBool() ||
          reopened.data(reopened.index(1), GameRoles::Pinned).toBool());

  // The source picker lists only sources that have games, whatever the filters show.
  const QStringList withGames{QStringLiteral("Demo"), QStringLiteral("Dolphin"), QStringLiteral("RetroArch")};
  QCOMPARE(library.librarySources(), withGames);
  // Hiding every Dolphin game drops Dolphin until hidden games show, and the list follows the rows.
  const auto toggleDolphinHidden = [&games] {
    for (int row = 0; row < games.rowCount(); ++row) {
      const QModelIndex game = games.index(row);
      if (!game.data(GameRoles::IsPortal).toBool() &&
          game.data(GameRoles::Source).toString() == QStringLiteral("Dolphin"))
        games.toggleHidden(row);
    }
  };
  QSignalSpy sourcesChanged(&library, &LibraryFilterModel::librarySourcesChanged);
  toggleDolphinHidden();
  QCOMPARE(library.librarySources(), (QStringList{QStringLiteral("Demo"), QStringLiteral("RetroArch")}));
  QVERIFY(!sourcesChanged.isEmpty());
  library.setShowHidden(true);
  QCOMPARE(library.librarySources(), withGames);
  library.setShowHidden(false);
  toggleDolphinHidden();
  QCOMPARE(library.librarySources(), withGames);

  // Source filters combine, and the console card follows its games' source.
  library.setFixedCardSystems({QStringLiteral("gamecube")});
  library.setSourceFilters({QStringLiteral("Dolphin")});
  QCOMPARE(count("Dolphin"), 2);
  QCOMPARE(portalCount(), 0);  // one system goes straight to its games
  QVERIFY(!library.hasConsoleCards());
  library.toggleSource(QStringLiteral("Demo"));
  QCOMPARE(library.rowCount(), 50 + 1 + 1);
  QVERIFY(library.sourceSelected(QStringLiteral("demo")));
  library.setSourceFilter(QStringLiteral("Emulated"));
  QCOMPARE(library.sourceFilter(), QStringLiteral("Emulated"));
  QVERIFY(library.sourcesSelected(LibraryFilterModel::emulatorSources()));
  QCOMPARE(count("Demo"), 0);
  QCOMPARE(portalCount(), 3);
  QCOMPARE(library.librarySources(), withGames);
  library.toggleSources(LibraryFilterModel::emulatorSources());
  QVERIFY(library.sourceFilters().isEmpty());

  // Games view ignores the old size cap. Only explicit overrides keep cards.
  QVERIFY(library.hasConsoleCards());
  library.setConsoleExpandLimit(2);
  library.setFixedCardSystems(settings.fixedCardSystems());
  library.setExpandConsoles(true);
  QCOMPARE(count("Dolphin"), 1);  // explicit card override, plus pinned Zelda
  QCOMPARE(count("RetroArch"), 4);
  QCOMPARE(portalCount(), 1);
  settings.setConsoleLayout(QStringLiteral("gamecube"), QStringLiteral("follow"));
  library.setFixedCardSystems(settings.fixedCardSystems());
  QVERIFY(settings.consoleLayouts().isEmpty());
  QCOMPARE(count("Dolphin"), 2);
  QCOMPARE(portalCount(), 0);
  QCOMPARE(count("RetroArch"), 4);
  library.setExpandConsoles(false);
  QCOMPARE(portalCount(), 3);
  QCOMPARE(count("RetroArch"), 0);

  // Inside a console, every game of that system shows, pinned or not, and search stays inside.
  library.setConsoleFilter(QStringLiteral("snes"));
  QCOMPARE(library.rowCount(), 3);
  library.setSearchText(QStringLiteral("B"));
  QCOMPARE(library.rowCount(), 1);
  library.setSearchText({});
  library.setSourceFilters({QStringLiteral("Demo")});
  QVERIFY(library.consoleFilter().isEmpty());
  QCOMPARE(library.rowCount(), 50);
  // Favorites and search count the games inside cards, not the portal's own flags.
  library.setSourceFilters({});
  library.setConsoleFilter(QStringLiteral("snes"));
  library.toggleFavorite(0);
  library.setConsoleFilter({});
  library.setMode(LibraryFilterModel::Mode::Favorites);
  QCOMPARE(portalCount(),1);
  for (int row = 0; row < library.rowCount(); ++row)
    if (library.get(row).value("isPortal").toBool()) QCOMPARE(library.get(row).value("subtitle").toString(),QStringLiteral("1 game"));
  library.setMode(LibraryFilterModel::Mode::All);
  settings.setConsoleLayout(QStringLiteral("snes"),QStringLiteral("library"));
  portals.setCardSystems(settings.cardSystems());
  library.setCardSystems(settings.cardSystems());
  QCOMPARE(count("RetroArch"),3);
  QCOMPARE(portalCount(),2);
  library.setExpandConsoles(true);
  QCOMPARE(count("RetroArch"),4);
  QCOMPARE(portalCount(),0);

  // Discovery of a second Dolphin system restores grouping. Search alone must
  // not change that decision, and returning to one system flattens it again.
  library.setExpandConsoles(false);
  library.setSourceFilters({QStringLiteral("Dolphin")});
  QCOMPARE(count("Dolphin"), 2);
  QCOMPARE(portalCount(), 0);
  createDolphinFixture(dolphinRoot, discs);
  cubes.refreshFromRoots({dolphinRoot});
  QCOMPARE(cubes.rowCount(), 3);
  QCOMPARE(count("Dolphin"), 1); // pinned Zelda
  QCOMPARE(portalCount(), 2);
  // A search is for games: it lists the match from inside its console, not the console's
  // card, and the cards are back once the search is cleared.
  library.setSearchText(QStringLiteral("Mario Kart Wii"));
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(portalCount(), 0);
  QVERIFY(library.get(0).value("title").toString().contains(QStringLiteral("Mario Kart Wii")));
  QCOMPARE(library.get(0).value("source").toString(), QStringLiteral("Dolphin"));
  library.setSearchText(QStringLiteral("no such game"));
  QCOMPARE(library.rowCount(), 0);
  library.setSearchText({});
  QCOMPARE(count("Dolphin"), 1);
  QCOMPARE(portalCount(), 2);
  QVERIFY(QFile::remove(discs + QStringLiteral("/nested/Mario Kart Wii (USA).wbfs")));
  cubes.refreshFromRoots({dolphinRoot});
  QCOMPARE(count("Dolphin"), 2);
  QCOMPARE(portalCount(), 0);
}

void CoreTests::libraryOnlyResetsWhenGamesActuallyMove() {
  QTemporaryDir temp;
  RescanningSourceModel source(4);
  UnifiedGameModel library(temp.filePath("library.sqlite3"));
  library.addSourceModel(&source);
  QCOMPARE(library.rowCount(), 4);

  QSignalSpy resets(&library, &QAbstractItemModel::modelReset);
  QSignalSpy inserted(&library, &QAbstractItemModel::rowsInserted);

  // Nine sources scan on startup and most find exactly what was already there. A reset throws
  // away every card on screen along with its artwork, so a scan that changed nothing must say
  // nothing. This is what made the grid blink repeatedly through startup.
  for (int scan = 0; scan < 5; ++scan)
    source.rescanFindingNothingNew();
  QCOMPARE(resets.count(), 0);
  QCOMPARE(inserted.count(), 0);
  QCOMPARE(library.rowCount(), 4);

  // A source that finished scanning and found more games appends them, keeping the cards that
  // are already on screen.
  source.grow(3);
  QCOMPARE(resets.count(), 0);
  QCOMPARE(inserted.count(), 1);
  QCOMPARE(library.rowCount(), 7);
  QCOMPARE(inserted.first().at(1).toInt(), 4);
  QCOMPARE(inserted.first().at(2).toInt(), 6);

  // A reset is still correct when games genuinely move or disappear.
  source.loseFirstGame();
  QCOMPARE(resets.count(), 1);
  QCOMPARE(library.rowCount(), 6);
}

void CoreTests::coverCacheDecodesArtworkOnce() {
  QTemporaryDir temp;
  const QString path = temp.filePath("cover.png");
  QImage art(600, 900, QImage::Format_RGB32);
  art.fill(Qt::darkMagenta);
  QVERIFY(art.save(path));

  CoverImageProvider provider(16);
  QSize produced;
  const QSize wanted(128, 192);
  const QImage first = provider.requestImage("f" + path, &produced, wanted);
  QVERIFY(!first.isNull());
  QCOMPARE(provider.misses(), 1);
  QCOMPARE(provider.hits(), 0);
  // Artwork is decoded to the size the card asked for, keeping its proportions.
  QCOMPARE(first.size(), QSize(128, 192));

  // The same card asking again is served from memory. Without this a library of any size read
  // every cover from disk again on each scroll and filter change.
  const QImage again = provider.requestImage("f" + path, &produced, wanted);
  QCOMPARE(again, first);
  QCOMPARE(provider.misses(), 1);
  QCOMPARE(provider.hits(), 1);

  // A different size is different artwork to a card, so it is decoded on its own.
  provider.requestImage("f" + path, &produced, QSize(256, 384));
  QCOMPARE(provider.misses(), 2);

  // Anything that is not marked as a file or as bundled art is refused rather than guessed at.
  QVERIFY(provider.requestImage("http://example.com/cover.png", &produced, wanted).isNull());
  QVERIFY(provider.requestImage("f" + temp.filePath("missing.png"), &produced, wanted).isNull());
}

void CoreTests::metadataMatchingKeepsPlatformsAndEditions() {
  QCOMPARE(GameMetadata::normalizedTitle("Chrono Trigger (USA)"), QStringLiteral("chrono trigger"));
  // ROM sets tag every dump. None of it reaches IGDB, so none of it may reach the comparison.
  const QString zelda = QStringLiteral("legend of zelda a link to the past");
  QCOMPARE(GameMetadata::normalizedTitle("Tetris Attack (NA)"), QStringLiteral("tetris attack"));
  QCOMPARE(GameMetadata::normalizedTitle("Star Fox (EU, Rev 1)"), QStringLiteral("star fox"));
  QCOMPARE(GameMetadata::normalizedTitle("Super Goal! 2 (JP, Rev 1.01)"), QStringLiteral("super goal 2"));
  QCOMPARE(GameMetadata::normalizedTitle("Donkey Kong Country (NA) [!]"), QStringLiteral("donkey kong country"));
  QCOMPARE(GameMetadata::normalizedTitle("90 Minutes (NTSC Conversion)"), QStringLiteral("90 minutes"));
  QCOMPARE(GameMetadata::normalizedTitle("Mega Man X3 (Prototype - NTSC Conversion)"), QStringLiteral("mega man x3"));
  QCOMPARE(GameMetadata::normalizedTitle("A Bug's Life (TW)"), QStringLiteral("bug s life"));
  // A translation note runs to any number of clauses and is still just dump metadata.
  QCOMPARE(GameMetadata::normalizedTitle(
               "Slayers (English Translated by Dynamic Designs and Matt's Messy Room, Rev 1.01)"),
           QStringLiteral("slayers"));
  QCOMPARE(GameMetadata::normalizedTitle(
               "Cyber Knight (English Translated by Aeon Genesis, Rev 1.01 With Fixes by MTeam)"),
           QStringLiteral("cyber knight"));
  // A sorted article matches the way the catalogue writes it, before or without a subtitle.
  QCOMPARE(GameMetadata::normalizedTitle("Legend of Zelda, The - A Link to the Past (NA)"), zelda);
  QCOMPARE(GameMetadata::normalizedTitle("The Legend of Zelda: A Link to the Past"), zelda);
  QCOMPARE(GameMetadata::normalizedTitle("Lion King, The (NA)"), QStringLiteral("lion king"));
  // Editions, remasters and real subtitles are not dump tags and stay in the title.
  QCOMPARE(GameMetadata::normalizedTitle("Sonic 3 (& Knuckles)"), QStringLiteral("sonic 3 and knuckles"));
  QVERIFY(GameMetadata::normalizedTitle("Alan Wake (Remastered)").contains("remastered"));
  QVERIFY(GameMetadata::normalizedTitle("Persona 3 Reload (Digital Deluxe Edition)").contains("deluxe"));
  QVERIFY(GameMetadata::normalizedTitle("Runner2 (Future Legend of Rhythm Alien)").contains("rhythm alien"));
  QCOMPARE(GameMetadata::normalizedTitle("Prototype 2"), QStringLiteral("prototype 2"));
  QCOMPARE(GameMetadata::normalizedTitle("Super Mario All-Stars (NA)"),
           QStringLiteral("super mario all stars"));

  // Every identification rule folded into one value. If this fails, a rule changed: raise
  // GameMetadata::kMatchVersion alongside it and update this expectation, or every library
  // already out there stays on answers the rules would no longer give.
  QCOMPARE(GameMetadata::matchingRulesFingerprint(), QByteArray("cbe9aefe37ef0dbc"));
  QCOMPARE(GameMetadata::kMatchVersion, 6);

  // An entry decided by older matching rules is stale however recently it was written, so a
  // matching fix reaches an existing library on the next update instead of a month later.
  const qint64 now = 1788700000;
  QVariantMap current{{"matchVersion", GameMetadata::kMatchVersion}, {"updated", now - 60}};
  QVERIFY(!GameMetadata::needsIdentifying(current, now));
  QVariantMap olderRules{{"matchVersion", GameMetadata::kMatchVersion - 1}, {"updated", now - 60}};
  QVERIFY(GameMetadata::needsIdentifying(olderRules, now));
  QVERIFY(GameMetadata::needsIdentifying(QVariantMap{{"updated", now - 60}}, now));
  QVariantMap aged{{"matchVersion", GameMetadata::kMatchVersion},
                   {"updated", now - GameMetadata::kRatingFreshnessSeconds - 1}};
  QVERIFY(GameMetadata::needsIdentifying(aged, now));

  // A small system must not sit behind a large one. Games on screen come first, then the rest
  // is taken a system at a time in turn, so eight N64 games are reached immediately rather than
  // after 1,387 SNES ROMs.
  QList<QVariantMap> waiting;
  for (int i = 0; i < 6; ++i)
    waiting.append({{"metadataKey", QStringLiteral("snes-%1").arg(i)}, {"system", "snes"}});
  waiting.append({{"metadataKey", "n64-0"}, {"system", "n64"}});
  waiting.append({{"metadataKey", "n64-1"}, {"system", "n64"}});
  waiting.append({{"metadataKey", "dc-0"}, {"system", "dreamcast"}});
  const auto ordered = GameMetadata::orderForIdentification(waiting, {QStringLiteral("snes-4")});
  QCOMPARE(ordered.size(), waiting.size());
  // What is on screen is identified first.
  QCOMPARE(ordered.at(0).value("metadataKey").toString(), QStringLiteral("snes-4"));
  // Then one game per system in turn, so no system waits for another to finish.
  QCOMPARE(ordered.at(1).value("system").toString(), QStringLiteral("snes"));
  QCOMPARE(ordered.at(2).value("system").toString(), QStringLiteral("n64"));
  QCOMPARE(ordered.at(3).value("system").toString(), QStringLiteral("dreamcast"));
  QCOMPARE(ordered.at(4).value("system").toString(), QStringLiteral("snes"));
  QCOMPARE(ordered.at(5).value("system").toString(), QStringLiteral("n64"));
  // Both N64 games and the Dreamcast game are reached well before the SNES shelf finishes.
  int lastSnes = 0;
  for (int i = 0; i < ordered.size(); ++i)
    if (ordered.at(i).value("system").toString() == QStringLiteral("snes"))
      lastSnes = i;
  for (int i = 0; i < ordered.size(); ++i)
    if (ordered.at(i).value("system").toString() != QStringLiteral("snes"))
      QVERIFY(i < lastSnes);

  // A downloaded portrait replaces whatever artwork a game already has, so it is only worth
  // fetching when that artwork is missing or cannot serve as a cover.
  QTemporaryDir artwork;
  const auto write = [&artwork](const QString& name, int width, int height) {
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::darkCyan);
    const QString path = artwork.filePath(name);
    return image.save(path) ? path : QString{};
  };
  const QString capsule = write("steam.jpg", 600, 900);      // Steam's official library capsule
  const QString icon = write("switch.png", 1024, 1024);      // a Switch dump's square icon
  const QString boxScan = write("snes.png", 700, 500);       // a wide SNES box scan
  QVERIFY(!capsule.isEmpty() && !icon.isEmpty() && !boxScan.isEmpty());
  // Official portrait artwork is never replaced, whether it arrives as a path or a file URL.
  QVERIFY(!GameMetadata::wantsPortraitCover("", "GOG", capsule));
  QVERIFY(!GameMetadata::wantsPortraitCover("", "GOG", QUrl::fromLocalFile(capsule).toString()));
  // A Steam capsule keeps priority when present, but a preload or unreleased app can have no
  // capsule yet, so its identified IGDB cover must remain available as a fallback.
  QVERIFY(!GameMetadata::wantsPortraitCover("", "Steam", capsule));
  QVERIFY(GameMetadata::wantsPortraitCover("", "Steam", ""));
  // A square icon crops a logo off the card, so those games may take a portrait.
  QVERIFY(GameMetadata::wantsPortraitCover("switch", "Ryujinx", icon));
  QVERIFY(GameMetadata::wantsPortraitCover("ps4", "shadPS4", icon));
  // A box printed wide cannot fill a card, so those take a portrait whatever system they are.
  QVERIFY(GameMetadata::wantsPortraitCover("snes", "RetroArch", boxScan));
  QVERIFY(GameMetadata::wantsPortraitCover("n64", "RetroArch", boxScan));
  QVERIFY(GameMetadata::wantsPortraitCover("dreamcast", "RetroArch", icon));
  // A box printed portrait already works as a cover and is authentic, so it is kept. NES boxes
  // and GameTDB covers are both this shape.
  const QString nesBox = write("nes.png", 640, 880);
  QVERIFY(!nesBox.isEmpty());
  QVERIFY(!GameMetadata::wantsPortraitCover("nes", "RetroArch", nesBox));
  QVERIFY(!GameMetadata::wantsPortraitCover("Nintendo - Nintendo Entertainment System", "RetroArch", nesBox));
  QVERIFY(!GameMetadata::wantsPortraitCover("gamecube", "Dolphin", capsule));
  // A game with no artwork at all has nothing to lose.
  QVERIFY(GameMetadata::wantsPortraitCover("", "Lutris", ""));
  QVERIFY(GameMetadata::wantsPortraitCover("", "Lutris", artwork.filePath("missing.png")));
  QVERIFY(GameMetadata::normalizedTitle("Metroid Prime") != GameMetadata::normalizedTitle("Metroid Prime Remastered"));
  QVERIFY(GameMetadata::normalizedTitle("Final Fantasy VII") != GameMetadata::normalizedTitle("Final Fantasy VIII"));
  QVERIFY(GameMetadata::normalizedTitle("Super Mario World") != GameMetadata::normalizedTitle("Super \"Mario\" World"));
  QVERIFY(!GameMetadata::searchQuery("Super Mario World (USA)", "snes").contains("USA"));
  QVERIFY(GameMetadata::searchQuery("Super Mario World (USA)", "snes", false)
              .contains("search \"Super Mario World (USA)\";"));
  QVERIFY(GameMetadata::searchQuery("Super Back to the Future (English Translated)", "snes", false)
              .contains("search \"Super Back to the Future (English Translated)\";"));
  QVERIFY(GameMetadata::searchQuery("Mario", "unknown-console").isEmpty());
  // A Japanese release is catalogued under its own machine, so both are searched.
  QVERIFY(GameMetadata::searchQuery("Alcahest", "snes").contains("platforms = (19,58)"));
  QCOMPARE(GameMetadata::platformIds("snes"), QList<int>({19, 58}));
  QVERIFY(GameMetadata::platformIds("unknown-console").isEmpty());
  // Xbox 360 games come from Xenia and match IGDB platform 12.
  QCOMPARE(GameMetadata::platformIds("xbox360"), QList<int>({12}));
  QVERIFY(GameMetadata::searchQuery("Dante's Inferno", "xbox360").contains("platforms = (12)"));
  QVERIFY(GameMetadata::searchQuery("Mario", "gamecube").contains("platforms = (21)"));
  const auto matches = GameMetadata::parseMatches(R"json([
    {"id":1,"name":"Metroid Prime","platforms":[21],"total_rating":89.5,"total_rating_count":300},
    {"id":2,"name":"Metroid Prime Remastered","platforms":[130],"total_rating":94,"total_rating_count":90},
    {"id":3,"name":"Unrated","platforms":[21]},
    {"id":4,"name":"Bad rating","platforms":[21],"total_rating":999,"total_rating_count":1},
    {"id":0,"name":"Invalid","platforms":[21]}])json", QList<int>{21});
  QCOMPARE(matches.size(),3);
  QCOMPARE(matches.at(0).toMap().value("rating").toInt(),90);
  QCOMPARE(matches.at(1).toMap().value("rating").toInt(),-1);
  QCOMPARE(matches.at(2).toMap().value("rating").toInt(),-1);
  QVERIFY(GameMetadata::parseMatches("{broken", QList<int>{21}).isEmpty());
  // A Super Famicom listing is the same cartridge as its Super Nintendo release.
  const auto regional = GameMetadata::parseMatches(
      R"json([{"id":9,"name":"Alcahest","platforms":[58]}])json", QList<int>{19, 58});
  QCOMPARE(regional.size(), 1);
  QVERIFY(GameMetadata::parseMatches(
              R"json([{"id":9,"name":"Alcahest","platforms":[58]}])json", QList<int>{19})
          .isEmpty());
  // Accents and a publisher in front of a licensed title are not different games.
  QCOMPARE(GameMetadata::normalizedTitle("Pokemon Stadium 2"),
           GameMetadata::normalizedTitle("Pokémon Stadium 2"));
  const auto covers = GameMetadata::parseCovers(R"json({"success":true,"data":[
    {"id":1,"width":600,"height":900,"url":"https://cdn2.steamgriddb.com/grid/good.png"},
    {"id":2,"width":512,"height":512,"url":"https://cdn2.steamgriddb.com/grid/square.png"},
    {"id":3,"width":600,"height":900,"nsfw":true,"url":"https://cdn2.steamgriddb.com/grid/flagged.png"},
    {"id":4,"width":600,"height":900,"url":"https://untrusted.example/image.png"}]})json");
  QCOMPARE(covers.size(),1);
  const auto ranked = GameMetadata::parseCovers(R"json({"success":true,"data":[
    {"id":1,"width":600,"height":900,"score":2,"url":"https://cdn2.steamgriddb.com/grid/a.png"},
    {"id":2,"width":600,"height":900,"score":8,"url":"https://cdn2.steamgriddb.com/grid/b.png"},
    {"id":3,"width":600,"height":900,"score":8,"url":"https://cdn2.steamgriddb.com/grid/c.png"},
    {"id":2,"width":600,"height":900,"score":20,"url":"https://cdn2.steamgriddb.com/grid/d.png"},
    {"id":4,"width":600,"height":900,"score":20,"url":"https://cdn2.steamgriddb.com/grid/a.png"},
    {"id":5,"width":600,"height":900,"humor":true,"score":99,"url":"https://cdn2.steamgriddb.com/grid/e.png"}]})json");
  QCOMPARE(ranked.size(), 3);
  QCOMPARE(ranked.at(0).toMap().value("id").toInt(), 2);
  QCOMPARE(ranked.at(1).toMap().value("id").toInt(), 3);
  QCOMPARE(ranked.at(2).toMap().value("id").toInt(), 1);

  QVERIFY(!GameMetadata::trustedImageUrl(QUrl("http://cdn2.steamgriddb.com/grid/image.png")));
  QVERIFY(!GameMetadata::trustedImageUrl(QUrl("https://cdn2.steamgriddb.com.evil.example/image.png")));
}

void CoreTests::metadataCarriesReleaseCreditsGenresAndSummary() {
  const auto matches = GameMetadata::parseMatches(R"json([
    {"id": 42, "name": "A Great Game", "platforms": [6, 130],
     "first_release_date": 870048000, "total_rating": 88.4, "total_rating_count": 1200,
     "genres": [{"id": 4, "name": "Fighting"}, {"id": 12, "name": "Role-playing (RPG)"}],
     "summary": "  A tale of  things.\nLine two.  ",
     "involved_companies": [
       {"id": 1, "company": {"id": 11, "name": "Dev Studio"}, "developer": true},
       {"id": 2, "company": {"id": 12, "name": "Dev Studio"}, "developer": true},
       {"id": 3, "company": {"id": 13, "name": "Publisher Co"}, "publisher": true},
       {"id": 4, "company": {"id": 14, "name": ""}, "developer": true},
       {"id": 5, "company": {"id": 15, "name": "Late Publisher"}, "developer": false,
        "publisher": true}
     ]}])json",
                                                  QList<int>{6});
  QCOMPARE(matches.size(), 1);
  const auto match = matches.first().toMap();
  QCOMPARE(match.value("year").toInt(), 1997);
  QVERIFY(match.value("releaseText").toString().endsWith(QStringLiteral("1997")));
  QCOMPARE(match.value("genres").toStringList(),
           QStringList({QStringLiteral("Fighting"), QStringLiteral("Role-playing (RPG)")}));
  QCOMPARE(match.value("developers").toStringList(), QStringList{QStringLiteral("Dev Studio")});
  QCOMPARE(match.value("publishers").toStringList(),
           QStringList({QStringLiteral("Publisher Co"), QStringLiteral("Late Publisher")}));
  QCOMPARE(match.value("summary").toString(), QStringLiteral("A tale of things. Line two."));
  QCOMPARE(GameMetadata::platformNames(QVariantList{6, 130, 99999}),
           QStringList({QStringLiteral("PC"), QStringLiteral("Switch")}));
}

void CoreTests::metadataPersistsRatingsAndPreservesCustomArt() {
  QTemporaryDir temp;
  const QString database = temp.filePath("library.sqlite3");
  MockGameModel source(nullptr, 3);
  UnifiedGameModel games(database);
  games.addSourceModel(&source);
  const QString key = games.data(games.index(1),GameRoles::MetadataKey).toString();
  QVERIFY(!key.isEmpty());
  const QString portrait = temp.filePath("portrait.png");
  const QString custom = temp.filePath("custom.png");
  QImage image(600,900,QImage::Format_RGB32); image.fill(Qt::blue); QVERIFY(image.save(portrait));
  image.fill(Qt::red); QVERIFY(image.save(custom));
  { GameMetadata metadata(database,nullptr); }
  {
    auto db = QSqlDatabase::addDatabase("QSQLITE","metadata-test"); db.setDatabaseName(database); QVERIFY(db.open());
    QSqlQuery query(db); query.prepare("INSERT INTO game_metadata(game_key,payload) VALUES(?,?)");
    query.addBindValue(key);
    query.addBindValue(QJsonDocument(QJsonObject{{"igdbId",1},{"rating",92},{"ratingCount",20},{"portrait",portrait}}).toJson());
    QVERIFY(query.exec()); db.close();
  }
  QSqlDatabase::removeDatabase("metadata-test");
  {
    GameMetadata metadata(database,nullptr); games.setMetadata(&metadata);
    QCOMPARE(games.data(games.index(1),GameRoles::Rating).toInt(),92);
    QCOMPARE(games.data(games.index(0),GameRoles::Rating).toInt(),-1);
    QCOMPARE(games.data(games.index(1),GameRoles::CoverPath).toString(),QUrl::fromLocalFile(portrait).toString());
    LibraryFilterModel library; library.setSourceModel(&games); library.setSortMode(LibraryFilterModel::SortMode::Rating);
    QCOMPARE(library.get(0).value("metadataKey").toString(),key);
    QVERIFY(games.setCustomCover(1,QUrl::fromLocalFile(custom)));
    const QVariant chosen = games.data(games.index(1),GameRoles::CoverPath);
    QVERIFY(chosen.toString() != QUrl::fromLocalFile(portrait).toString());
    metadata.inspect({{"metadataKey",key}}); metadata.rejectMatch();
    QCOMPARE(games.data(games.index(1),GameRoles::CoverPath),chosen);
    QCOMPARE(games.data(games.index(1),GameRoles::Rating).toInt(),-1);
    games.setMetadata(nullptr);
  }
  GameMetadata reopened(database,nullptr);
  QVERIFY(reopened.entry(key).value("rejected").toBool());
  QVERIFY(!reopened.entry(key).contains("igdbId"));
}

void CoreTests::coverSizesPersistIndependently() {
  QTemporaryDir temp;
  const QString path = temp.filePath("config.toml");
  AppSettings settings(path);
  QCOMPARE(settings.coverSize(),100);
  QCOMPARE(settings.couchCoverSize(),100);
  settings.setCoverSize(70); settings.setCouchCoverSize(140);
  AppSettings restored(path);
  QCOMPARE(restored.coverSize(),70); QCOMPARE(restored.couchCoverSize(),140);
  restored.setCoverSize(-100); restored.setCouchCoverSize(10000);
  QCOMPARE(restored.coverSize(),60); QCOMPARE(restored.couchCoverSize(),160);
  AppSettings clamped(path);
  QCOMPARE(clamped.coverSize(),60); QCOMPARE(clamped.couchCoverSize(),160);
  clamped.setCoverSize(100);
  QCOMPARE(clamped.couchCoverSize(),160);
}

void CoreTests::controllerNavigationFollowsWindowFocus() {
  ControllerInput controller;
  controller.setWindowFocused(true);
  QVERIFY(controller.inputEnabled());
  controller.setWindowFocused(false);
  QVERIFY(!controller.inputEnabled());
  controller.setWindowFocused(true);
  QVERIFY(controller.inputEnabled());
  controller.setWindowFocused(false);
  QVERIFY(!controller.inputEnabled());
  controller.setWindowFocused(true);
  QVERIFY(controller.inputEnabled());
  QWindow root, dialog, other;
  dialog.setTransientParent(&root);
  QVERIFY(ControllerFocusGuard::ownsWindow(&root,&root));
  QVERIFY(ControllerFocusGuard::ownsWindow(&root,&dialog));
  QVERIFY(!ControllerFocusGuard::ownsWindow(&root,&other));
  QVERIFY(!ControllerFocusGuard::ownsWindow(&root,nullptr));
}


namespace {
class PortraitFixtureReply final : public QNetworkReply {
public:
  PortraitFixtureReply(const QNetworkRequest& request, QByteArray body, QObject* parent, int status = 200)
      : QNetworkReply(parent), m_body(std::move(body)) {
    setRequest(request);
    setUrl(request.url());
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
    if (status >= 400) setError(QNetworkReply::ContentNotFoundError, "fixture error");
    open(QIODevice::ReadOnly);
    QTimer::singleShot(0, this, [this] {
      emit readyRead();
      setFinished(true);
      emit finished();
    });
  }
  void abort() override {}
  qint64 bytesAvailable() const override { return m_body.size() - m_offset + QNetworkReply::bytesAvailable(); }
protected:
  qint64 readData(char* data, qint64 maximum) override {
    const qint64 length = qMin(maximum, m_body.size() - m_offset);
    if (length <= 0) return -1;
    memcpy(data, m_body.constData() + m_offset, length);
    m_offset += length;
    return length;
  }
private:
  QByteArray m_body;
  qint64 m_offset = 0;
};
class LibretroFixtureNetwork final : public QNetworkAccessManager {
public:
  int status = 503;
  int requests = 0;
  QByteArray png;
protected:
  QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
    ++requests;
    return new PortraitFixtureReply(request, png, this, status);
  }
};
class PortraitFixtureNetwork final : public QNetworkAccessManager {
public:
  QList<QNetworkRequest> requests;
  QByteArray png;
  QHash<QString, QByteArray> searches;
protected:
  QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
    requests.append(request);
    QByteArray body = png;
    if (request.url().host() == "www.steamgriddb.com") {
      const QString id = request.url().path().section('/', -1);
      if (request.url().path().contains("/search/"))
        body = searches.value(id, R"({"success":true,"data":[]})");
      else body = QString(R"({"success":true,"data":[{"id":%1,"width":600,"height":900,"url":"https://cdn2.steamgriddb.com/grid/%1.png"}]})").arg(id).toUtf8();
    }
    return new PortraitFixtureReply(request, body, this);
  }
};
}

void CoreTests::igdbCoverFallbackRespectsPriorityAndFailures() {
  QTemporaryDir temp;
  PortraitFixtureNetwork network;
  QImage image(400, 600, QImage::Format_RGB32);
  image.fill(Qt::green);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  LauncherOnlyModel source("Fallback game");
  UnifiedGameModel games;
  games.addSourceModel(&source);
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  games.setMetadata(&metadata);
  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();
  const QVariantMap original{{"igdbId", 123}, {"title", "Fallback game"},
      {"igdbCoverUrl", "https://images.igdb.com/igdb/image/upload/t_cover_big_2x/co123.jpg"}};
  metadata.persist(key, original);
  QSignalSpy changes(&games, &UnifiedGameModel::dataChanged);
  metadata.m_active = {{"metadataKey", key}, {"system", "snes"}};
  metadata.m_busy = true;
  metadata.gridSearch();
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy(), 5000);
  const QString fallback = metadata.entry(key).value("fallbackCover").toString();
  QVERIFY(QFileInfo::exists(fallback));
  QCOMPARE(games.data(games.index(0), GameRoles::CoverPath).toString(), QUrl::fromLocalFile(fallback).toString());
  QVERIFY(!changes.isEmpty());
  QCOMPARE(network.requests.size(), 1);
  QVERIFY(network.requests.first().rawHeader("Authorization").isEmpty());

  const QString preferred = temp.filePath("preferred.png");
  QVERIFY(image.save(preferred));
  auto entry = metadata.entry(key);
  entry["portrait"] = preferred;
  metadata.persist(key, entry);
  QCOMPARE(games.data(games.index(0), GameRoles::CoverPath).toString(), QUrl::fromLocalFile(preferred).toString());
  entry.remove("portrait");
  entry["identityAmbiguous"] = true;
  metadata.persist(key, entry);
  QVERIFY(games.data(games.index(0), GameRoles::CoverPath).toString().isEmpty());
  entry.remove("identityAmbiguous");
  metadata.persist(key, entry);
  LauncherOnlyModel covered("Fallback game", preferred);
  UnifiedGameModel coveredGames;
  coveredGames.addSourceModel(&covered);
  coveredGames.setMetadata(&metadata);
  QCOMPARE(coveredGames.data(coveredGames.index(0), GameRoles::CoverPath).toString(), QUrl::fromLocalFile(preferred).toString());
  metadata.clearPortraitCache();
  QVERIFY(!QFileInfo::exists(fallback));
  QVERIFY(!metadata.entry(key).contains("fallbackCover"));
  QVERIFY(!metadata.entry(key).contains("igdbCoverAttempt"));

  // Invalid image responses finish once and respect the retry delay.
  network.png = "not an image";
  metadata.persist(key, original);
  metadata.m_busy = true;
  metadata.gridSearch();
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy(), 5000);
  QCOMPARE(network.requests.size(), 2);
  QVERIFY(!metadata.entry(key).contains("fallbackCover"));
  metadata.m_busy = true;
  metadata.gridSearch();
  QVERIFY(!metadata.busy());
  QCOMPARE(network.requests.size(), 2);
  auto untrusted = original;
  untrusted["igdbCoverUrl"] = "https://example.com/igdb/image/upload/t_cover_big_2x/co123.jpg";
  metadata.persist(key, untrusted);
  metadata.m_busy = true;
  metadata.gridSearch();
  QVERIFY(!metadata.busy());
  QCOMPARE(network.requests.size(), 2);
  // The SNES bootleg has the same title as the official N64 game. A known
  // IGDB identity must not make a title-only SteamGridDB result safe to choose.
  metadata.m_gridKey = "offline-fixture-key";
  metadata.m_active["title"] = "Pokemon Stadium (TW)";
  metadata.persist(key, {{"igdbId", 163098}, {"title", "Pokémon Stadium"}});
  metadata.m_busy = true;
  metadata.gridSearch();
  QVERIFY(!metadata.busy());
  QCOMPARE(network.requests.size(), 2);
}

void CoreTests::steamMissingCapsuleUsesIgdbFallback() {
  QTemporaryDir temp;
  PortraitFixtureNetwork network;
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::darkGreen);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));

  LauncherOnlyModel missingCapsule(QStringLiteral("PRAGMATA"), {}, QStringLiteral("Steam"));
  UnifiedGameModel games;
  games.addSourceModel(&missingCapsule);
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  games.setMetadata(&metadata);
  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();
  metadata.persist(key,
                   {{"igdbId", 134612},
                    {"title", "PRAGMATA"},
                    {"igdbCoverUrl", "https://images.igdb.com/igdb/image/upload/t_cover_big_2x/cobxnx.jpg"}});
  metadata.m_gridKey = QByteArrayLiteral("offline-fixture-key");
  metadata.m_active = {{"metadataKey", key},
                       {"source", "Steam"},
                       {"system", ""},
                       {"title", "PRAGMATA"}};
  metadata.m_busy = true;
  metadata.gridSearch();
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy(), 5000);
  QCOMPARE(network.requests.size(), 1);
  QCOMPARE(network.requests.constFirst().url().host(), QStringLiteral("images.igdb.com"));
  const QString fallback = metadata.entry(key).value("fallbackCover").toString();
  QVERIFY(QFileInfo::exists(fallback));
  QCOMPARE(games.data(games.index(0), GameRoles::CoverPath).toString(),
           QUrl::fromLocalFile(fallback).toString());

  metadata.m_busy = true;
  metadata.gridSearch();
  QVERIFY(!metadata.busy());
  QCOMPARE(network.requests.size(), 1);

  const QString capsule = temp.filePath("steam-capsule.jpg");
  QVERIFY(image.save(capsule));
  LauncherOnlyModel withCapsule(QStringLiteral("PRAGMATA"), capsule, QStringLiteral("Steam"));
  UnifiedGameModel covered;
  covered.addSourceModel(&withCapsule);
  covered.setMetadata(&metadata);
  QCOMPARE(covered.data(covered.index(0), GameRoles::CoverPath).toString(),
           QUrl::fromLocalFile(capsule).toString());
}

void CoreTests::artworkAliasesAndSharedIdentityRecoverMissingCovers() {
  QTemporaryDir temp;
  PortraitFixtureNetwork network;
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  network.searches.insert("Regional Adventure", R"({"success":true,"data":[{"id":11,"name":"Regional Adventure","release_date":788918400}]})");
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  metadata.m_gridKey = "offline-fixture-key";
  QVariantMap entry{{"igdbId", 123}, {"title", "Original Adventure"}, {"year", 1995},
      {"platform", "SNES"}, {"updated", 123456}, {"rating", 87},
      {"alternativeNames", QVariantList{QVariantMap{{"name", "OA"}, {"comment", "Acronym"}},
          QVariantMap{{"name", "Regional Adventure"}, {"comment", "Alternative title"}}}}};
  QCOMPARE(GameMetadata::artworkSearchTitles(entry), QStringList({"Original Adventure", "Regional Adventure"}));
  metadata.persist("first", entry);
  metadata.m_active = {{"metadataKey", "first"}, {"source", "RetroArch"}, {"system", "SNES"}};
  metadata.m_busy = true;
  metadata.gridSearch();
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy(), 5000);
  const auto downloaded = metadata.entry("first");
  QVERIFY(QFileInfo::exists(downloaded.value("portrait").toString()));
  QCOMPARE(downloaded.value("gridId").toLongLong(), 11);
  QCOMPARE(downloaded.value("updated").toInt(), 123456);
  QCOMPARE(network.requests.size(), 4);
  QVERIFY(GameMetadata::canSharePortrait(entry, downloaded));
  auto other = entry;
  other["igdbId"] = 456;
  QVERIFY(!GameMetadata::canSharePortrait(other, downloaded));
  other = entry; other["platform"] = "Game Boy Advance";
  QVERIFY(!GameMetadata::canSharePortrait(other, downloaded));
  other = entry; other["edition"] = "Remake";
  QVERIFY(!GameMetadata::canSharePortrait(other, downloaded));
  other = entry; other["identityAmbiguous"] = true;
  QVERIFY(!GameMetadata::canSharePortrait(other, downloaded));
  metadata.persist("second", entry);
  metadata.m_active["metadataKey"] = "second";
  metadata.m_busy = true;
  metadata.gridSearch();
  QVERIFY(!metadata.busy());
  QCOMPARE(metadata.entry("second").value("portrait"), downloaded.value("portrait"));
  QCOMPARE(network.requests.size(), 4); // Sharing requires no new request or file copy.
}

void CoreTests::portraitBatchContinuesAndKeepsRatingTimestamp() {
  QTemporaryDir temp;
  PortraitFixtureNetwork network;
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  MockGameModel source(nullptr, 2);
  UnifiedGameModel games;
  games.addSourceModel(&source);
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  metadata.setLibrary(&games);
  metadata.m_gridKey = "offline-fixture-key";
  const qint64 ratingUpdated = QDateTime::currentSecsSinceEpoch() - 3600;
  QStringList keys;
  for (int row = 0; row < games.rowCount(); ++row) {
    const QString key = games.data(games.index(row), GameRoles::MetadataKey).toString();
    keys.append(key);
    // Written under the current cover rules, so the stored grid game is trusted and the batch
    // goes straight to its covers. An entry from older rules is re-searched instead; that is
    // covered by unconfirmedGridSelectionIsDroppedOnARulesChange.
    metadata.persist(key, {{"igdbId", row + 1}, {"gridId", row + 11},
                           {"coverRules", GameMetadata::kCoverRulesVersion},
                           {"updated", ratingUpdated}, {"rating", 90}});
  }
  QCOMPARE(keys.size(), 2);
  bool idleWithPendingGames = false;
  connect(&metadata, &GameMetadata::changed, &metadata, [&] {
    if (metadata.pending() > 0 && !metadata.busy())
      idleWithPendingGames = true;
  });
  metadata.refreshLibrary();
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy() && metadata.pending() == 0, 5000);
  QVERIFY(!idleWithPendingGames);
  QCOMPARE(network.requests.size(), 4);
  for (const auto& key : keys) {
    const auto entry = metadata.entry(key);
    QVERIFY(QFileInfo::exists(entry.value("portrait").toString()));
    QCOMPARE(entry.value("updated").toLongLong(), ratingUpdated);
    QCOMPARE(entry.value("rating").toInt(), 90);
    QVERIFY(entry.value("portraitUpdated").toLongLong() >= ratingUpdated);
  }
  for (const auto& request : network.requests) {
    if (request.url().host() == "www.steamgriddb.com")
      QCOMPARE(request.rawHeader("Authorization"), QByteArray("Bearer offline-fixture-key"));
    else
      QVERIFY(request.rawHeader("Authorization").isEmpty());
  }

  // A queued game still owns the updater between requests. Credential actions
  // must not start in that gap, and a scheduled next() must respect Stop.
  metadata.m_queue.enqueue({{"metadataKey", keys.first()}});
  QVERIFY(metadata.busy());
  metadata.storeGridKey("invalid");
  QVERIFY(metadata.status() != "That SteamGridDB API key is invalid");
  metadata.cancel();
  QVERIFY(!metadata.busy());
  QCOMPARE(metadata.pending(), 0);
  metadata.next();
  QCOMPARE(metadata.status(), QString("Metadata update stopped"));
  QCOMPARE(network.requests.size(), 4);
}

void CoreTests::automaticLibraryPassCanBeTurnedOff() {
  // Connecting IGDB or SteamGridDB starts a background pass over the whole library. The switch
  // in Settings stops it, so titles are sent only when someone asks.
  QTemporaryDir temp;
  {
    AppSettings settings(temp.filePath("config.toml"));
    QVERIFY(settings.metadataAutoIdentify());
    settings.setMetadataAutoIdentify(false);
  }
  {
    AppSettings restored(temp.filePath("config.toml"));
    QVERIFY(!restored.metadataAutoIdentify());
  }

  PortraitFixtureNetwork network;
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  MockGameModel source(nullptr, 2);
  UnifiedGameModel games;
  games.addSourceModel(&source);
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  metadata.setLibrary(&games);
  metadata.m_gridKey = "offline-fixture-key";
  QStringList keys;
  for (int row = 0; row < games.rowCount(); ++row) {
    const QString key = games.data(games.index(row), GameRoles::MetadataKey).toString();
    keys.append(key);
    metadata.persist(key, {{"igdbId", row + 1}, {"gridId", row + 11},
                           {"coverRules", GameMetadata::kCoverRulesVersion}});
  }
  QCOMPARE(keys.size(), 2);

  metadata.setAutomaticPass(false);
  QVERIFY(!metadata.m_settle.isActive());
  metadata.continueLibraryPass();
  QVERIFY(!metadata.busy());
  QCOMPARE(metadata.pending(), 0);
  QVERIFY(network.requests.isEmpty());

  // Turned back on, the pass resumes by itself. Turning it off again mid-pass stops the rest.
  metadata.setAutomaticPass(true);
  QVERIFY(metadata.m_settle.isActive());
  metadata.m_settle.stop();
  metadata.continueLibraryPass();
  QCOMPARE(metadata.pending(), 2);
  metadata.setAutomaticPass(false);
  QCOMPARE(metadata.pending(), 1);
  QCOMPARE(metadata.status(), QString("Stopping after the current request"));
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy(), 5000);
  QCOMPARE(network.requests.size(), 2);
  const int fetched = QFileInfo::exists(metadata.entry(keys[0]).value("portrait").toString()) +
                      QFileInfo::exists(metadata.entry(keys[1]).value("portrait").toString());
  QCOMPARE(fetched, 1);
  // Most of the library was skipped, so it must not read as up to date.
  QCOMPARE(metadata.status(), QString("Automatic library lookups are off"));

  // Asking still works with the switch off.
  metadata.refreshLibrary();
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy() && metadata.pending() == 0, 5000);
  QCOMPARE(network.requests.size(), 4);
  for (const auto& key : keys)
    QVERIFY(QFileInfo::exists(metadata.entry(key).value("portrait").toString()));

  // Flipping the switch while an asked-for update runs leaves that update alone.
  for (int row = 0; row < keys.size(); ++row)
    metadata.persist(keys[row], {{"igdbId", row + 1}, {"gridId", row + 11},
                                 {"coverRules", GameMetadata::kCoverRulesVersion}});
  metadata.refreshLibrary();
  QCOMPARE(metadata.pending(), 2);
  metadata.setAutomaticPass(true);
  metadata.m_settle.stop();
  metadata.setAutomaticPass(false);
  QCOMPARE(metadata.pending(), 2);
  QTRY_VERIFY_WITH_TIMEOUT(!metadata.busy() && metadata.pending() == 0, 5000);
  QCOMPARE(network.requests.size(), 8);
  QVERIFY(metadata.status() != QString("Automatic library lookups are off"));
}

void CoreTests::portraitSelectionCompletesOnlyAfterSuccessfulSave() {
  QTemporaryDir temp;
  PortraitFixtureNetwork network;
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  MockGameModel source(nullptr, 1);
  UnifiedGameModel games(temp.filePath("library.sqlite3"));
  games.addSourceModel(&source);
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  metadata.setLibrary(&games);
  metadata.m_gridKey = "offline-fixture-key";
  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();
  metadata.persist(
      key, {{"igdbId", 1}, {"gridId", 11}, {"coverRules", GameMetadata::kCoverRulesVersion}});
  metadata.inspect({{"metadataKey", key}});
  QSignalSpy selected(&metadata, &GameMetadata::portraitSelected);
  metadata.findCovers();
  QTRY_VERIFY(!metadata.busy());
  QCOMPARE(metadata.covers().size(), 1);
  QSignalSpy stateChanges(&metadata, &GameMetadata::changed);
  metadata.chooseCover(0);
  QVERIFY(metadata.busy());
  QVERIFY(!stateChanges.isEmpty());
  QCOMPARE(selected.count(), 0);
  QTRY_VERIFY(!metadata.busy());
  QCOMPARE(selected.count(), 1);
  QCOMPARE(selected.first().first().toString(), key);
  QVERIFY(metadata.covers().isEmpty());
  QVERIFY(QFileInfo::exists(metadata.current().value("portrait").toString()));

  metadata.findCovers();
  QTRY_VERIFY(!metadata.busy());
  QCOMPARE(metadata.covers().size(), 1);
  network.png = "invalid image";
  metadata.chooseCover(0);
  QTRY_VERIFY(!metadata.busy());
  QCOMPARE(selected.count(), 1);
  QCOMPARE(metadata.covers().size(), 1);
  QCOMPARE(metadata.status(), QString("Downloaded cover has unexpected dimensions"));
}

void CoreTests::libretroCoverFailuresRemainRetryable() {
  QTemporaryDir temp;
  LibretroFixtureNetwork network;
  QImage image(32, 48, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  RetroArchGameModel model(temp.filePath("library.sqlite3"), nullptr, nullptr, nullptr, &network);
  const QString id = QUuid::createUuid().toString(QUuid::Id128);
  const QString path = RetroArchGameModel::libretroCoverCachePath(id);
  const auto cleanup = qScopeGuard([&] {
    QFile::remove(path);
    QFile::remove(path + ".missing");
    QFile::remove(path + ".missing-v2");
  });
  RetroArchGameModel::Game game;
  game.retroArch.gameId = id;
  game.retroArch.title = "Fixture (NA)";
  game.retroArch.system = "Nintendo - Super Nintendo Entertainment System";
  model.m_games.append(game);
  // Old markers may have come from a timeout and cannot be trusted.
  writeFile(path + ".missing", "");
  model.requestCover(id);
  QTRY_COMPARE(model.m_activeCoverDownloads, 0);
  QCOMPARE(network.requests, 1);
  QVERIFY(!QFileInfo::exists(path + ".missing-v2"));
  QVERIFY(!model.m_failedCovers.contains(id));
  model.requestCover(id);
  QCOMPARE(network.requests, 1); // Transient failures have a short retry delay.
  model.m_coverRetryAfter.clear();
  network.status = 429;
  model.requestCover(id);
  QTRY_COMPARE(model.m_activeCoverDownloads, 0);
  QCOMPARE(network.requests, 2);
  QVERIFY(!QFileInfo::exists(path + ".missing-v2"));
  QVERIFY(!model.m_failedCovers.contains(id));
  model.m_coverRetryAfter.clear();
  network.status = 200;
  model.requestCover(id);
  QTRY_VERIFY(QFileInfo::exists(path));
  QVERIFY(model.m_pendingCovers.isEmpty());
  QCOMPARE(model.data(model.index(0), GameRoles::CoverPath).toString(), QUrl::fromLocalFile(path).toString());

  QFile::remove(path);
  model.m_games[0].retroArch.coverPath.clear();
  network.status = 404;
  model.requestCover(id);
  QTRY_VERIFY(model.m_failedCovers.contains(id));
  QVERIFY(QFileInfo::exists(path + ".missing-v2"));
  const int attempts = network.requests;
  model.requestCover(id);
  QCOMPARE(network.requests, attempts);

  // Fast scrolling exceeds the bounded queue. An evicted request must be accepted
  // again when the visible-card timer asks for it, rather than remaining pending.
  network.status = 503;
  QString evicted;
  for (int i = 0; i < 80; ++i) {
    auto queued = game;
    queued.retroArch.gameId = id + QString::number(i);
    if (i == 4) evicted = queued.retroArch.gameId;
    model.m_games.append(queued);
    model.requestCover(queued.retroArch.gameId);
  }
  QVERIFY(!model.m_pendingCovers.contains(evicted));
  model.requestCover(evicted);
  QVERIFY(model.m_pendingCovers.contains(evicted));
  QTRY_VERIFY(model.m_pendingCovers.isEmpty());
  QCOMPARE(model.m_activeCoverDownloads, 0);
}

void CoreTests::unconfirmedGridSelectionIsDroppedOnARulesChange() {
  // Opening a candidate in the cover panel used to store it immediately. Since the background
  // pass short circuits on a stored grid game, one glance at the wrong Disney game pinned Goof
  // Troop to Darkwing Duck for good and the pass then fetched Darkwing Duck's artwork by itself.
  // A stored selection with no portrait to show for it was never confirmed by anyone, so a
  // rules change drops it and looks again.
  QTemporaryDir temp;
  PortraitFixtureNetwork network;
  QImage image(600, 900, QImage::Format_RGB32);
  image.fill(Qt::blue);
  QBuffer buffer(&network.png);
  QVERIFY(buffer.open(QIODevice::WriteOnly));
  QVERIFY(image.save(&buffer, "PNG"));
  MockGameModel source(nullptr, 1);
  UnifiedGameModel games(temp.filePath("library.sqlite3"));
  games.addSourceModel(&source);
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  metadata.setLibrary(&games);
  metadata.m_gridKey = "offline-fixture-key";
  const QString key = games.data(games.index(0), GameRoles::MetadataKey).toString();

  // An entry from older rules, carrying a grid game nobody ever took a cover from.
  metadata.persist(
      key, {{"igdbId", 1}, {"gridId", 1657}, {"coverRules", GameMetadata::kCoverRulesVersion - 1}});
  metadata.inspect({{"metadataKey", key}});
  metadata.findCovers();
  QTRY_VERIFY(!metadata.busy());
  QVERIFY(!metadata.entry(key).contains("gridId"));
  // It was looked up again rather than trusted, so the search went out.
  QVERIFY(std::any_of(network.requests.cbegin(), network.requests.cend(), [](const auto& request) {
    return request.url().path().contains(QStringLiteral("/search/autocomplete/"));
  }));

  // A selection that did produce a portrait is somebody's actual choice and is left alone.
  metadata.persist(key, {{"igdbId", 1},
                         {"gridId", 1657},
                         {"portrait", temp.filePath("chosen.jpg")},
                         {"coverRules", GameMetadata::kCoverRulesVersion - 1}});
  QVERIFY(image.save(temp.filePath("chosen.jpg"), "JPG"));
  metadata.inspect({{"metadataKey", key}});
  metadata.findCovers();
  QTRY_VERIFY(!metadata.busy());
  QCOMPARE(metadata.entry(key).value("gridId").toLongLong(), qint64(1657));

  // Clearing by hand takes the selection back and lets the next pass look again straight away,
  // rather than leaving the game to wait out the day-long backoff.
  metadata.clearGridSelection();
  const auto cleared = metadata.entry(key);
  QVERIFY(!cleared.contains("gridId"));
  QVERIFY(!cleared.contains("portrait"));
  QVERIFY(!cleared.contains("coverAttempt"));
  QVERIFY(GameMetadata::needsCoverAttempt(cleared, QDateTime::currentSecsSinceEpoch()));

  // And a name typed by hand is what gets searched for, which is the only way to reach a game
  // the two catalogues disagree about: SteamGridDB files Dragon Quest V under its English name.
  network.requests.clear();
  metadata.searchCovers(QStringLiteral("Hand of the Heavenly Bride"));
  QTRY_VERIFY(!metadata.busy());
  QVERIFY(std::any_of(network.requests.cbegin(), network.requests.cend(), [](const auto& request) {
    return QUrl::fromPercentEncoding(request.url().path().toUtf8())
        .endsWith(QStringLiteral("/Hand of the Heavenly Bride"));
  }));
  network.requests.clear();
  metadata.searchCovers(QStringLiteral("looney tones (nintendo)"));
  QTRY_VERIFY(!metadata.busy());
  QVERIFY(!network.requests.isEmpty());
  QVERIFY(network.requests.last().url().path().endsWith("/looney tones (nintendo)"));

}

void CoreTests::metadataCatalogueSpellingsKeepIdentityBoundaries() {
  QVERIFY(GameMetadata::equivalentTitle("Clay Fighter 2", "ClayFighter 2"));
  QVERIFY(GameMetadata::equivalentTitle("Dream T.V.", "Dream TV"));
  QVERIFY(GameMetadata::equivalentTitle("Mickey & Donald", "Mickey and Donald"));
  QVERIFY(GameMetadata::equivalentTitle("Super Back to the Future, Part II", "Super Back to the Future II"));
  QVERIFY(!GameMetadata::equivalentTitle("Game 1 2", "Game 12"));
  QVERIFY(!GameMetadata::equivalentTitle("Super Back to the Future II", "Super Back to the Future III"));
  QVERIFY(!GameMetadata::equivalentTitle("The Lion King", "The Lion King III: Timon & Pumbaa"));
  QVERIFY(!GameMetadata::equivalentTitle("Mr. Bloppy Saves the World", "Mr. Bloopy Saves the World"));
  QVERIFY(GameMetadata::discoveryQuery("Super Back to the Future, Part II", "snes")
              .contains("name ~ *\"fut\"*"));
  QVERIFY(GameMetadata::discoveryQuery("Game", "unknown").isEmpty());
  QVERIFY(GameMetadata::discoveryQuery("123", "snes").isEmpty());

  QFile file(QStringLiteral(OMAKADE_FIXTURE_DIR "/matching-audit/snes-spellings.json"));
  QVERIFY(file.open(QIODevice::ReadOnly));
  const auto fixture = QJsonDocument::fromJson(file.readAll()).array();
  QTemporaryDir temp;
  QFile sourceCover(temp.filePath("source.png"));
  QVERIFY(sourceCover.open(QIODevice::WriteOnly));
  sourceCover.close();
  PortraitFixtureNetwork network;
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  const QList<QPair<QString, qint64>> cases{
      {"Clay Fighter 2 - Judgment Clay (NA)", 73298},
      {"Dream T.V. (NA)", 93573},
      {"Bushi Seiryuuden - Futari no Yuusha (English Translated by DDSTranslation, Rev 2)", 16294},
      {"Super Back to the Future, Part II (English Translated by Mteam)", 8520},
      {"Wolfenstein 3-D (NA)", 306944},
      {"EarthBound (NA)", 2899},
      {"Mother 2: Perfect Edition", 305370}};
  for (const auto& [title, expected] : cases) {
    metadata.m_active = {{"metadataKey", title}, {"title", title}, {"system", "snes"}, {"sourceCoverPath", sourceCover.fileName()}};
    metadata.m_manual = false;
    metadata.m_busy = true;
    metadata.m_aliasRetried = true;
    metadata.m_igdbStage = "discovery";
    metadata.matchResult(QJsonDocument(fixture).toJson(), {});
    QCOMPARE(metadata.entry(title).value("igdbId").toLongLong(), expected);
  }
  const QByteArray regional = R"([{"id":1,"name":"Regional Game","platforms":[19]},
                                  {"id":2,"name":"Regional Game","platforms":[58]}])";
  for (const auto& [title, expected] : QList<QPair<QString, qint64>>{
           {"Regional Game (NA)", 1}, {"Regional Game (JP)", 2},
           {"Regional Game", 0}, {"Regional Game (USA, Japan)", 0}}) {
    metadata.m_active = {{"metadataKey", title}, {"title", title}, {"system", "snes"}};
    metadata.m_busy = true;
    metadata.m_aliasRetried = true;
    metadata.m_igdbStage = "discovery";
    metadata.matchResult(regional, {});
    QCOMPARE(metadata.entry(title).value("igdbId").toLongLong(), expected);
  }
  // A matching name from another platform still cannot identify this ROM.
  metadata.m_active = {{"metadataKey", "wrong-platform"}, {"title", "Dream TV"}, {"system", "n64"}};
  metadata.m_busy = true;
  metadata.matchResult(QJsonDocument(fixture).toJson(), {});
  QVERIFY(!metadata.entry("wrong-platform").contains("igdbId"));
}

void CoreTests::metadataAuditRecoversLiveCatalogueMatches() {
  QFile file(QStringLiteral(OMAKADE_FIXTURE_DIR "/matching-audit/snes-recovery.json"));
  QVERIFY(file.open(QIODevice::ReadOnly));
  const auto cases = QJsonDocument::fromJson(file.readAll()).array();
  QCOMPARE(cases.size(), 68);
  QTemporaryDir temp;
  QFile sourceCover(temp.filePath("source.png"));
  QVERIFY(sourceCover.open(QIODevice::WriteOnly));
  sourceCover.close();
  PortraitFixtureNetwork network;
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr, nullptr, &network);
  for (const auto& value : cases) {
    const auto row = value.toObject();
    const QString title = row.value("title").toString();
    metadata.m_active = {{"metadataKey", title}, {"title", title}, {"system", "snes"}, {"sourceCoverPath", sourceCover.fileName()}};
    metadata.m_manual = false;
    metadata.m_busy = true;
    metadata.m_aliasRetried = true;
    metadata.m_discoveryRetried = true;
    metadata.m_igdbStage = row.value("stage").toString();
    metadata.matchResult(QJsonDocument(row.value("response").toArray()).toJson(), {});
    QVERIFY2(metadata.entry(title).value("igdbId").toLongLong() == row.value("expected").toInteger(),
             qPrintable(title));
  }
}

void CoreTests::manualSearchFieldsSurviveMetadataUpdates() {
  QTemporaryDir temp;
  GameMetadata metadata(temp.filePath("metadata.sqlite3"), nullptr);
  OmarchyTheme theme(temp.filePath("state"), temp.filePath("config"));
  struct Preferences : QQmlPropertyMap {
    Preferences() : QQmlPropertyMap(this, nullptr) {}
  } preferences;
  preferences.insert("reducedMotion", true);
  QQmlEngine engine;
  engine.rootContext()->setContextProperty("Metadata", &metadata);
  engine.rootContext()->setContextProperty("Theme", &theme);
  engine.rootContext()->setContextProperty("Preferences", &preferences);
  engine.rootContext()->setContextProperty("Controller", static_cast<QObject*>(nullptr));
  engine.rootContext()->setContextProperty("Insights", static_cast<QObject*>(nullptr));
  QQmlComponent component(&engine, QUrl::fromLocalFile(
      QStringLiteral(OMAKADE_FIXTURE_DIR "/../../qml/components/GameMetadataEditor.qml")));
  const QVariantMap game{{"metadataKey", "search-test"}, {"system", "snes"},
                         {"title", "Super Back to the Future, Part II (English Translated)"}};
  QScopedPointer<QObject> editor(component.createWithInitialProperties({{"game", game}}));
  QVERIFY2(editor, qPrintable(component.errorString()));
  auto* title = editor->findChild<QObject*>("metadataTitleField");
  auto* cover = editor->findChild<QObject*>("metadataCoverField");
  QVERIFY(title && cover);
  QCOMPARE(title->property("text").toString(), QString("Super Back to the Future, Part II"));
  QCOMPARE(cover->property("text").toString(), QString("Super Back to the Future, Part II"));
  QCOMPARE(metadata.searchTitle("Game (Director's Cut) (USA, Rev 1)"), QString("Game (Director's Cut)"));
  QCOMPARE(metadata.searchTitle("Legend of Zelda, The (USA)"), QString("The Legend of Zelda"));
  // TextInput's native editing keeps a text binding alive. remove()/insert() reproduce
  // the user's edit, unlike setProperty("text"), which can hide this regression.
  auto edit = [](QObject* field, const QString& text) {
    const int length = field->property("text").toString().size();
    QMetaObject::invokeMethod(field, "remove", Q_ARG(int, 0), Q_ARG(int, length));
    QMetaObject::invokeMethod(field, "insert", Q_ARG(int, 0), Q_ARG(QString, text));
  };
  edit(title, "Super Back to the Future, Part II");
  edit(cover, "looney tones (nintendo)");
  metadata.inspect(game); // Updating the panel must not reset either draft.
  QCOMPARE(title->property("text").toString(), QString("Super Back to the Future, Part II"));
  QCOMPARE(cover->property("text").toString(), QString("looney tones (nintendo)"));
  edit(title, "");
  edit(cover, "");
  metadata.inspect(game);
  QCOMPARE(title->property("text").toString(), QString());
  QCOMPARE(cover->property("text").toString(), QString());
  const QVariantMap next{{"metadataKey", "other-game"}, {"title", "Next Game"}, {"system", "snes"}};
  editor->setProperty("game", next);
  QTRY_COMPARE(title->property("text").toString(), QString("Next Game"));
  QCOMPARE(cover->property("text").toString(), QString("Next Game"));
}
