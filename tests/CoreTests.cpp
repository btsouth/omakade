#include "achievements/AchievementModel.h"
#include "achievements/RetroAchievementsApi.h"
#include "achievements/RetroAchievementsHasher.h"
#include "achievements/RetroAchievementsService.h"
#include "library/ArtworkPersistence.h"
#include "library/CoverCachePolicy.h"
#include "metadata/GameMetadata.h"
#include "metadata/RegionalMetadata.h"
#include <QBuffer>
#include <QLockFile>
#include <QNetworkReply>
#include <QProcess>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlPropertyMap>
#include <QStandardItemModel>
#include <csignal>
#include <openssl/evp.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <unistd.h>

#include "achievements/SteamAchievementApi.h"
#include "app/AppSettings.h"
#include "app/SingleInstance.h"
#include "artwork/CoverImageProvider.h"
#include "artwork/SwitchTitleReader.h"
#include "artwork/TgaImage.h"
#include "artwork/ZArchiveReader.h"
#include "backup/BackupArchive.h"
#include "backup/BackupDatabase.h"
#include "backup/BackupSnapshot.h"
#include "input/ControllerFocusGuard.h"
#include "input/ControllerInput.h"
#include "input/CouchCursorManager.h"
#include "launch/GameLauncher.h"
#include "launch/RetroArchHome.h"
#include "launch/PlayRequest.h"
#include "launch/SteamLauncher.h"
#include "library/BattleNetGameModel.h"
#include "library/CemuGameModel.h"
#include "library/ConsoleCatalog.h"
#include "library/ConsolePortalModel.h"
#include "library/DolphinGameModel.h"
#include "library/FaugusGameModel.h"
#include "library/GameRoles.h"
#include "library/HeroicGameModel.h"
#include "library/HomeModel.h"
#include "library/PlayStats.h"
#include "library/LibraryFilterModel.h"
#include "library/LibraryRepair.h"
#include "library/LutrisGameModel.h"
#include "library/ManualGameModel.h"
#include "library/LauncherGameModel.h"
#include "library/NativePortAdvisor.h"
#include "library/MelondsGameModel.h"
#include "library/MockGameModel.h"
#include "library/Pcsx2GameModel.h"
#include "library/UserDateFormat.h"
#include "library/PpssppGameModel.h"
#include "library/PersonalDataRules.h"
#include "library/ReviewAvailability.h"
#include "library/SavedFilterRules.h"
#include "saves/SaveBackups.h"
#include "library/RetroArchGameModel.h"
#include "library/Rpcs3GameModel.h"
#include "library/RyujinxGameModel.h"
#include "library/Shadps4GameModel.h"
#include "library/SteamGameModel.h"
#include "library/SteamOwnedGamesApi.h"
#include "library/UnifiedGameModel.h"
#include "library/LichiiGameModel.h"
#include "library/XeniaGameModel.h"
#include "metadata/GameInsightsService.h"
#include "metadata/IgdbApi.h"
#include "sources/battlenet/BattleNetScanner.h"
#include "sources/cemu/CemuScanner.h"
#include "sources/lichii/LichiiScanner.h"
#include "sources/xenia/XeniaScanner.h"
#include "sources/dolphin/DolphinScanner.h"
#include "sources/faugus/FaugusScanner.h"
#include "sources/heroic/HeroicScanner.h"
#include "sources/lutris/LutrisScanner.h"
#include "sources/pcsx2/Pcsx2Scanner.h"
#include "sources/ppsspp/PpssppScanner.h"
#include "sources/rpcs3/Rpcs3Scanner.h"
#include "sources/retro/RomFolderScanner.h"
#include "sources/retroarch/RetroArchScanner.h"
#include "sources/romm/RommScanner.h"
#include "sources/ryujinx/RyujinxScanner.h"
#include "sources/shadps4/Shadps4Scanner.h"
#include "sources/steam/SteamScanner.h"
#include "sources/melonds/MelondsScanner.h"
#include "sources/steam/ValveKeyValues.h"
#include "sources/desktop/DesktopEntry.h"
#include "sources/kyty/KytyScanner.h"
#include "sources/ports/NativePortScanner.h"
#include "sources/ports/PortCatalog.h"
#include "saves/SaveLayouts.h"
#include "streaming/SunshineIntegration.h"
#include "theme/OmarchyTheme.h"
#include "tracking/AttributionAdapter.h"
#include "tracking/PlaySessionStore.h"
#include "tracking/PrivateStorage.h"
#include "tracking/ProcFs.h"
#include "tracking/HyprlandWindows.h"
#include "tracking/ProcessMatcher.h"
#include "tracking/SessionDatabase.h"
#include "tracking/DiscordPresence.h"
#include "tracking/SessionDisplay.h"
#include "tracking/SessionRecorder.h"
#include "tracking/SessionTitleIndex.h"
#include "tracking/SessionStopper.h"
#include <zip.h>

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSemaphore>
#include <QtConcurrent>
#include <QSignalSpy>
#include <QIdentityProxyModel>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <QRandomGenerator>
#include <QBuffer>
#include <QCryptographicHash>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QWindow>

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <optional>
#include <thread>
#include <utility>

#include <QMutex>

namespace {
// A launcher-style source that, like Lutris or Heroic, has no Installed role at all.
class LauncherOnlyModel final : public QAbstractListModel {
public:
  explicit LauncherOnlyModel(QString title, QString coverPath = {}, QString source = "Lutris",
                             QObject* parent = nullptr)
      : QAbstractListModel(parent), m_title(std::move(title)), m_coverPath(std::move(coverPath)),
        m_source(std::move(source)) {}
  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override {
    return parent.isValid() ? 0 : 1;
  }
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid()) {
      return {};
    }
    switch (role) {
    case GameRoles::Title:
      return m_title;
    case GameRoles::Source:
      return m_source;
    case GameRoles::AppId:
      return QStringLiteral("celeste");
    case GameRoles::Runner:
      return QString{};
    case GameRoles::CoverPath:
      return m_coverPath.isEmpty() ? QString{} : QUrl::fromLocalFile(m_coverPath).toString();
    case GameRoles::Hidden:
    case GameRoles::Favorite:
      return false;
    default:
      return {};
    }
  }
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override {
    return {{GameRoles::Title, "title"},
            {GameRoles::Source, "source"},
            {GameRoles::AppId, "appId"},
            {GameRoles::Runner, "runner"},
            {GameRoles::CoverPath, "coverPath"},
            {GameRoles::Hidden, "hidden"}};
  }

private:
  QString m_title;
  QString m_coverPath;
  QString m_source;
};

// One library game with everything the stats figures read, including the installation path a
// session is recorded under. The demo model carries no paths, and the recorded side cannot be
// exercised without them.
struct StatsGame {
  QString title;
  QString source;
  QString system; // the console id the source models report, such as "switch"
  QString appId;
  QString path;
  QStringList genres;
  qint64 playtimeSeconds = 0;
  QString completion;
  int rating = 0;
  int ratingCount = 0;
  bool linked = false;
};

class StatsSourceModel final : public QAbstractListModel {
public:
  explicit StatsSourceModel(QVector<StatsGame> games) : m_games(std::move(games)) {}
  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override {
    return parent.isValid() ? 0 : static_cast<int>(m_games.size());
  }
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size())
      return {};
    const StatsGame& game = m_games.at(index.row());
    switch (role) {
    case GameRoles::Title:
      return game.title;
    case GameRoles::Source:
      return game.source;
    case GameRoles::System:
      return game.system;
    case GameRoles::AppId:
      return game.appId;
    case GameRoles::Runner:
      return QString{};
    case GameRoles::InstallPath:
      return game.path;
    case GameRoles::Genres:
      return game.genres;
    case GameRoles::PlaytimeSeconds:
      return game.playtimeSeconds;
    case GameRoles::PlaytimeText:
      return GameRoles::formatPlaytime(game.playtimeSeconds);
    case GameRoles::CompletionStatus:
      return game.completion;
    case GameRoles::Rating:
      return game.rating;
    case GameRoles::RatingCount:
      return game.ratingCount;
    case GameRoles::Linked:
      return game.linked;
    case GameRoles::Hidden:
    case GameRoles::Favorite:
    case GameRoles::IsPortal:
      return false;
    default:
      return {};
    }
  }
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override { return GameRoles::names(); }

private:
  QVector<StatsGame> m_games;
};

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

void writeFile(const QString& path, const QByteArray& contents) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(file.errorString()));
  QCOMPARE(file.write(contents), contents.size());
}

QByteArray binaryCString(const QByteArray& value) {
  QByteArray out = value;
  out.append('\0');
  return out;
}

QByteArray binaryKey(char type, const QByteArray& key) {
  QByteArray out;
  out.append(type);
  out.append(binaryCString(key));
  return out;
}

QByteArray binaryStringField(const QByteArray& key, const QByteArray& value) {
  return binaryKey(0x01, key) + binaryCString(value);
}

QByteArray binaryIntField(const QByteArray& key, quint32 value) {
  QByteArray out = binaryKey(0x02, key);
  out.append(char(value & 0xff));
  out.append(char((value >> 8) & 0xff));
  out.append(char((value >> 16) & 0xff));
  out.append(char((value >> 24) & 0xff));
  return out;
}

QByteArray sampleShortcutsVdf(const QByteArray& iconPath) {
  QByteArray shortcut = binaryKey(0x00, "0");
  shortcut += binaryIntField("appid", 3236138358u);
  shortcut += binaryStringField("AppName", "Soulframe");
  shortcut += binaryStringField("Exe", "/games/Soulframe/Launcher.exe");
  shortcut += binaryStringField("StartDir", "/games/Soulframe");
  shortcut += binaryStringField("icon", iconPath);
  shortcut += binaryIntField("LastPlayTime", 1700000001);
  shortcut += binaryKey(0x00, "tags");
  shortcut += char(0x08);
  shortcut += char(0x08);

  QByteArray skipped = binaryKey(0x00, "1");
  skipped += binaryIntField("appid", 1);
  skipped += binaryStringField("AppName", "");
  skipped += char(0x08);

  QByteArray shortcuts = binaryKey(0x00, "shortcuts");
  shortcuts += shortcut;
  shortcuts += skipped;
  shortcuts += char(0x08);
  shortcuts += char(0x08);
  return shortcuts;
}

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

auto redirectPath(const QString& path) {
  const bool wasSet = qEnvironmentVariableIsSet("PATH");
  const QByteArray previous = qgetenv("PATH");
  qputenv("PATH", path.toUtf8());
  return qScopeGuard([wasSet, previous] {
    if (wasSet) {
      qputenv("PATH", previous);
    } else {
      qunsetenv("PATH");
    }
  });
}

auto redirectVariable(const char* name, const QByteArray& value) {
  const bool wasSet = qEnvironmentVariableIsSet(name);
  const QByteArray previous = qgetenv(name);
  qputenv(name, value);
  return qScopeGuard([name, wasSet, previous] {
    if (wasSet) {
      qputenv(name, previous);
    } else {
      qunsetenv(name);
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

QByteArray sampleTheme(const QByteArray& accent = "#7aa2f7") {
  return "mode = \"dark\"\n"
         "accent = \"" +
         accent +
         "\"\n"
         "selection = \"#292e42\"\n"
         "muted = \"#414868\"\n"
         "background = \"#1a1b26\"\n"
         "dark_background = \"#13141c\"\n"
         "darker_background = \"#0e0e14\"\n"
         "lighter_background = \"#24283b\"\n"
         "foreground = \"#a9b1d6\"\n"
         "dark_foreground = \"#565f89\"\n"
         "light_foreground = \"#b4bee6\"\n"
         "bright_foreground = \"#c0caf5\"\n"
         "red = \"#f7768e\"\n"
         "yellow = \"#e0af68\"\n"
         "green = \"#9ece6a\"\n"
         "cyan = \"#449dab\"\n"
         "blue = \"#7aa2f7\"\n"
         "magenta = \"#ad8ee6\"\n";
}

QByteArray manifest(const QByteArray& appId, const QByteArray& name,
                    const QByteArray& installDirectory) {
  return "\"AppState\"\n{\n\"appid\" \"" + appId + "\"\n\"name\" \"" + name +
         "\"\n\"StateFlags\" \"4\"\n\"installdir\" \"" + installDirectory + "\"\n}\n";
}

void createSteamFixture(const QString& root, const QString& secondLibrary) {
  const QByteArray folders = QStringLiteral("\"libraryfolders\"\n{\n\"0\" { \"path\" \"%1\" }\n"
                                            "\"1\" { \"path\" \"%2\" }\n}\n")
                                 .arg(root, secondLibrary)
                                 .toUtf8();
  writeFile(root + QStringLiteral("/config/libraryfolders.vdf"), folders);
  writeFile(root + QStringLiteral("/steamapps/appmanifest_10.acf"),
            manifest("10", "Counter-Strike", "Counter-Strike"));
  writeFile(root + QStringLiteral("/steamapps/appmanifest_1070560.acf"),
            manifest("1070560", "Steam Linux Runtime 1.0 (scout)", "SteamLinuxRuntime"));
  writeFile(secondLibrary + QStringLiteral("/steamapps/appmanifest_20.acf"),
            manifest("20", "Team Fortress Classic", "Team Fortress Classic"));
  writeFile(secondLibrary + QStringLiteral("/steamapps/appmanifest_10.acf"),
            manifest("10", "Counter-Strike", "Counter-Strike"));
  writeFile(root + QStringLiteral("/appcache/librarycache/10/library_600x900.jpg"), "cover");
  writeFile(root + QStringLiteral("/appcache/librarycache/20/header.jpg"), "landscape");
  writeFile(root + QStringLiteral("/appcache/librarycache/20/library_hero.jpg"), "hero");
  writeFile(root + QStringLiteral("/appcache/librarycache/20/hash/library_capsule.jpg"),
            "portrait");
  writeFile(root + QStringLiteral("/userdata/42/config/grid/10p.png"), "custom cover");
  writeFile(
      root + QStringLiteral("/userdata/42/config/librarycache/10.json"),
      R"([["achievements",{"data":{"nAchieved":1,"nTotal":2,"vecHighlight":[{"strID":"WIN_ONE","strName":"First Win","strDescription":"Win once","strImage":"","bAchieved":true,"rtUnlocked":1700000000,"flAchieved":42.5}],"vecUnachieved":[{"strID":"WIN_TWO","strName":"Second Win","strDescription":"Win twice","strImage":"","bAchieved":false,"flAchieved":20.0}],"vecAchievedHidden":[]}}]])");
  writeFile(root + QStringLiteral("/userdata/42/config/librarycache/achievement_progress.json"),
            R"({"mapCache":[[10,{"unlocked":1,"total":2}]]})");
  writeFile(root + QStringLiteral("/userdata/42/config/localconfig.vdf"),
            "\"UserLocalConfigStore\" { \"Software\" { \"Valve\" { \"Steam\" { \"apps\" { "
            "\"10\" { \"LastPlayed\" \"1700000000\" \"Playtime\" \"125\" } } } } } }\n");
}

void createLutrisFixture(const QString& dataRoot) {
  QDir().mkpath(dataRoot);
  const QString connection =
      QStringLiteral("lutris-fixture-%1").arg(QUuid::createUuid().toString());
  {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(dataRoot + QStringLiteral("/pga.db"));
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE games (id INTEGER PRIMARY KEY, slug TEXT, name TEXT, runner TEXT, directory "
        "TEXT, platform TEXT, year INTEGER, lastplayed INTEGER, playtime REAL, installed INTEGER, "
        "configpath TEXT)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO games VALUES(7, 'signal-hill', 'Signal Hill', 'wine', '/games/signal', "
        "'Windows', 2024, 1700000000, 2.5, 1, 'signal-hill')")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO games VALUES(8, 'not-installed', 'Not Installed', 'linux', '/games/no', "
        "'Linux', 2020, 0, 0, 0, 'not-installed')")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO games VALUES(9, 'broken', 'Broken Install', 'wine', '/games/broken', "
        "'Windows', 2020, 0, 0, 1, '')")));
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
  writeFile(dataRoot + QStringLiteral("/coverart/signal-hill.jpg"), "cover");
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

void createRetroArchFixture(const QString& root) {
  const QString content = root + QStringLiteral("/roms/Sonic & Tails.bin");
  const QString unassigned = root + QStringLiteral("/roms/Unassigned.nes");
  writeFile(content, "rom");
  writeFile(unassigned, "rom");
  writeFile(root + QStringLiteral("/retroarch.cfg"),
            QStringLiteral("playlist_directory = \"%1/playlists\"\n"
                           "thumbnails_directory = \"%1/thumbnails\"\n")
                .arg(root)
                .toUtf8());
  writeFile(
      root + QStringLiteral("/playlists/Sega - Mega Drive.lpl"),
      QStringLiteral(
          R"({"version":"1.5","default_core_path":"%1/cores/genesis_plus_gx_libretro.so","default_core_name":"Genesis Plus GX","items":[{"path":"%2","label":"Sonic & Tails","core_path":"DETECT","core_name":"DETECT","crc32":"00000000|crc","db_name":"Sega - Mega Drive.lpl"},{"path":"%2","label":"Duplicate","core_path":"DETECT","core_name":"DETECT"}]})")
          .arg(root, content)
          .toUtf8());
  writeFile(
      root + QStringLiteral("/playlists/Nintendo.lpl"),
      QStringLiteral(
          R"({"version":"1.5","default_core_path":"DETECT","default_core_name":"DETECT","items":[{"path":"%1","label":"Unassigned","core_path":"DETECT","core_name":"DETECT"}]})")
          .arg(unassigned)
          .toUtf8());
  writeFile(root + QStringLiteral("/thumbnails/Sega - Mega Drive/Named_Boxarts/Sonic _ Tails.png"),
            "cover");
  writeFile(root + QStringLiteral("/thumbnails/Sega - Mega Drive/Named_Snaps/Sonic _ Tails.png"),
            "hero");
  writeFile(
      root + QStringLiteral("/playlists/logs/Genesis Plus GX/Sonic & Tails.lrtl"),
      R"({"version":"1.0","runtime":"12:34:56","last_played":"2026-08-30 19:45:10","play_count":"4","state_slot":"0"})");
  writeFile(root + QStringLiteral("/playlists/content_history.lpl"),
            R"({"version":"1.5","items":[{"path":"/ignored","label":"Ignored"}]})");
}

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

QByteArray paramSfo(const QString& title, const QString& titleId, const QString& category,
                    const QString& savedataDirectory = {}, quint16 stringFormat = 0x0204) {
  struct Entry {
    QByteArray key;
    QByteArray value;
  };
  QList<Entry> entries = {
      {QByteArrayLiteral("CATEGORY"), category.toUtf8()},
      {QByteArrayLiteral("TITLE"), title.toUtf8()},
      {QByteArrayLiteral("TITLE_ID"), titleId.toUtf8()},
  };
  if (!savedataDirectory.isEmpty()) {
    entries.append({QByteArrayLiteral("SAVEDATA_DIRECTORY"), savedataDirectory.toUtf8()});
  }
  QByteArray keys;
  QByteArray values;
  QByteArray index;
  auto le16 = [](quint16 value) {
    QByteArray bytes(2, 0);
    bytes[0] = static_cast<char>(value & 0xff);
    bytes[1] = static_cast<char>((value >> 8) & 0xff);
    return bytes;
  };
  auto le32 = [](quint32 value) {
    QByteArray bytes(4, 0);
    for (int i = 0; i < 4; ++i) {
      bytes[i] = static_cast<char>((value >> (8 * i)) & 0xff);
    }
    return bytes;
  };
  for (const Entry& entry : entries) {
    const quint16 keyOffset = static_cast<quint16>(keys.size());
    keys += entry.key;
    keys += '\0';
    const QByteArray value = entry.value + '\0';
    const quint32 dataOffset = static_cast<quint32>(values.size());
    values += value;
    index += le16(keyOffset);
    index += le16(stringFormat);
    index += le32(static_cast<quint32>(value.size()));
    index += le32(static_cast<quint32>(value.size()));
    index += le32(dataOffset);
  }
  const quint32 keyTable = 20 + static_cast<quint32>(index.size());
  const quint32 dataTable = keyTable + static_cast<quint32>(keys.size());
  QByteArray out(QByteArray("\0PSF", 4));
  out += le32(0x00000101);
  out += le32(keyTable);
  out += le32(dataTable);
  out += le32(static_cast<quint32>(entries.size()));
  out += index;
  out += keys;
  out += values;
  return out;
}

QByteArray pspParamSfo(const QString& title, const QString& discId, const QString& version) {
  struct Entry {
    QByteArray key;
    QByteArray value;
  };
  const QList<Entry> entries = {
      {QByteArrayLiteral("DISC_ID"), discId.toUtf8()},
      {QByteArrayLiteral("DISC_VERSION"), version.toUtf8()},
      {QByteArrayLiteral("TITLE"), title.toUtf8()},
  };
  QByteArray keys;
  QByteArray values;
  QByteArray index;
  auto le16 = [](quint16 value) {
    QByteArray bytes(2, 0);
    bytes[0] = static_cast<char>(value & 0xff);
    bytes[1] = static_cast<char>((value >> 8) & 0xff);
    return bytes;
  };
  auto le32 = [](quint32 value) {
    QByteArray bytes(4, 0);
    for (int i = 0; i < 4; ++i) {
      bytes[i] = static_cast<char>((value >> (8 * i)) & 0xff);
    }
    return bytes;
  };
  for (const Entry& entry : entries) {
    const quint16 keyOffset = static_cast<quint16>(keys.size());
    keys += entry.key;
    keys += '\0';
    const QByteArray value = entry.value + '\0';
    const quint32 dataOffset = static_cast<quint32>(values.size());
    values += value;
    index += le16(keyOffset);
    index += le16(0x0204);
    index += le32(static_cast<quint32>(value.size()));
    index += le32(static_cast<quint32>(value.size()));
    index += le32(dataOffset);
  }
  const quint32 keyTable = 20 + static_cast<quint32>(index.size());
  const quint32 dataTable = keyTable + static_cast<quint32>(keys.size());
  QByteArray out(QByteArrayLiteral("\0PSF"));
  out += le32(0x00000101);
  out += le32(keyTable);
  out += le32(dataTable);
  out += le32(static_cast<quint32>(entries.size()));
  out += index;
  out += keys;
  out += values;
  return out;
}

QByteArray pspPbp(const QByteArray& sfo) {
  QByteArray out(QByteArrayLiteral("\0PBP"));
  auto le32 = [](quint32 value) {
    QByteArray bytes(4, 0);
    for (int i = 0; i < 4; ++i) {
      bytes[i] = static_cast<char>((value >> (8 * i)) & 0xff);
    }
    return bytes;
  };
  const quint32 first = 40;
  const quint32 second = first + static_cast<quint32>(sfo.size());
  out += le32(0x00010000);
  out += le32(first);
  out += le32(second);
  for (int index = 2; index < 8; ++index) {
    out += le32(second);
  }
  out += sfo;
  return out;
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

void createCemuFixture(const QString& root, const QString& gamesDirectory) {
  writeFile(root + QStringLiteral("/settings.xml"),
            QStringLiteral("<content><GamePaths><Entry>%1</Entry></GamePaths></content>")
                .arg(gamesDirectory)
                .toUtf8());
  const QString title = gamesDirectory + QStringLiteral("/Mario");
  writeFile(title + QStringLiteral("/code/app.xml"),
            "<title_id>0005000010101D00</title_id>");
  writeFile(title + QStringLiteral("/code/game.rpx"), "rpx");
  writeFile(title + QStringLiteral("/meta/meta.xml"),
            "<menu><title_id>0005000010101D00</title_id>"
            "<longname_en>Super Mario 3D World</longname_en></menu>");
  writeFile(title + QStringLiteral("/meta/iconTex.png"), "icon");
}

void createRpcs3Fixture(const QString& root) {
  writeFile(root + QStringLiteral("/vfs.yml"),
            QStringLiteral("$(EmulatorDir): \"\"\ngames_dir: \"games\"\n").toUtf8());
  const QString installed = root + QStringLiteral("/dev_hdd0/game/BCUS00001");
  writeFile(installed + QStringLiteral("/PARAM.SFO"),
            paramSfo(QStringLiteral("Homebrew Installed Game"), QStringLiteral("BCUS00001"),
                     QStringLiteral("HG"), {}, 0x0004));
  writeFile(installed + QStringLiteral("/USRDIR/EBOOT.BIN"), "elf");
  writeFile(root + QStringLiteral("/Icons/game_icons/BCUS00001/ICON0.PNG"), "icon");

  const QString automatic =
      root + QStringLiteral("/games/Automatic PS3 Game");
  writeFile(automatic + QStringLiteral("/PS3_GAME/PARAM.SFO"),
            paramSfo(QStringLiteral("Automatic PS3 Game"), QStringLiteral("BLUS00003"),
                     QStringLiteral("DG")));
  writeFile(automatic + QStringLiteral("/PS3_GAME/USRDIR/EBOOT.BIN"), "elf");

  const QString external = root + QStringLiteral("/external/External PS3 Game");
  writeFile(external + QStringLiteral("/PS3_GAME/PARAM.SFO"),
            paramSfo(QStringLiteral("External PS3 Game"), QStringLiteral("BLUS00002"),
                     QStringLiteral("DG")));
  writeFile(external + QStringLiteral("/PS3_GAME/USRDIR/EBOOT.BIN"), "elf");
  writeFile(root + QStringLiteral("/games.yml"),
            QStringLiteral("BLUS00002: \"%1\"\n").arg(external).toUtf8());

  const QString update = root + QStringLiteral("/games/PS3 Update");
  writeFile(update + QStringLiteral("/PARAM.SFO"),
            paramSfo(QStringLiteral("PS3 Update Data"), QStringLiteral("BLUS00004"),
                     QStringLiteral("GD")));
  writeFile(update + QStringLiteral("/USRDIR/EBOOT.BIN"), "elf");

  const QString savedata = root + QStringLiteral("/dev_hdd0/home/00000001/savedata");
  writeFile(savedata + QStringLiteral("/BLUS00002-SAVEDATA/PARAM.SFO"),
            paramSfo(QStringLiteral("External PS3 Game"), QStringLiteral("BLUS00002"),
                     QStringLiteral("SD"), QStringLiteral("BLUS00002-SAVEDATA")));
  writeFile(savedata + QStringLiteral("/BLUS00002-SAVEDATA/SAVE.BIN"), "save");
  writeFile(savedata + QStringLiteral("/BCUS00001-SAVEDATA/PARAM.SFO"),
            paramSfo(QStringLiteral("Other Game"), QStringLiteral("BCUS00001"),
                     QStringLiteral("SD"), QStringLiteral("BCUS00001-SAVEDATA")));
  writeFile(savedata + QStringLiteral("/BCUS00001-SAVEDATA/SAVE.BIN"), "other");
  writeFile(savedata + QStringLiteral("/.working_BLUS00002/PARAM.SFO"),
            paramSfo(QStringLiteral("External PS3 Game"), QStringLiteral("BLUS00002"),
                     QStringLiteral("SD"), QStringLiteral(".working_BLUS00002")));
}

void createPpssppFixture(const QString& root, const QString& romFolder) {
  const QString recent = root + QStringLiteral("/remembered/Recent Game.pbp");
  writeFile(recent, pspPbp(pspParamSfo(QStringLiteral("Recent PSP Game"),
                                       QStringLiteral("ULUS00001"), QStringLiteral("1.00"))));
  const QString pinned = root + QStringLiteral("/pinned/Pinned Game.pbp");
  writeFile(pinned, pspPbp(pspParamSfo(QStringLiteral("Pinned PSP Game"),
                                       QStringLiteral("ULUS00003"), QStringLiteral("1.01"))));
  writeFile(root + QStringLiteral("/PSP/SYSTEM/ppsspp.ini"),
            QStringLiteral("[Recent]\nFileName0 = \"%1\"\n[PinnedPaths]\nPath0 = \"%2\"\n")
                .arg(recent, root + QStringLiteral("/pinned"))
                .toUtf8());
  const QString homebrew =
      romFolder + QStringLiteral("/PSP/GAME/2048/EBOOT.PBP");
  writeFile(homebrew,
            pspPbp(pspParamSfo(QStringLiteral("PSP Homebrew"), QStringLiteral("ULUS00002"),
                               QStringLiteral("1.00"))));
  writeFile(romFolder + QStringLiteral("/Homebrew.elf"), "elf");
  writeFile(romFolder + QStringLiteral("/Broken.pbp"), "not a pbp");
  const QString savedata = root + QStringLiteral("/PSP/SAVEDATA");
  writeFile(savedata + QStringLiteral("/ULUS00002SAVE/DATA.BIN"), "save");
  writeFile(savedata + QStringLiteral("/ULUS99999SAVE/DATA.BIN"), "other");
  writeFile(root + QStringLiteral("/PSP/PPSSPP_STATE/ULUS00002_1.00_0.ppst"), "state");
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

class CoreTests final : public QObject {
  Q_OBJECT

private slots:
  void mockLibraryIsDeterministic();
  void installedSortOrdersTiesAndTracksChanges();
  void libraryFiltersByModeAndSearch();
  void librarySearchFindsTitlesTheWayPeopleTypeThem();
  void recentListsTheLastGamesPlayedNewestFirst();
  void playedTimesRefilterOnlyRecentAndOnceABatch();
  void changingSourceLeavesConsoleDrillIn();
  void randomPickRespectsFiltersAndLinkedIdentity();
  void savedFiltersPersistAndPreserveQueries();
  void metadataDiscoveryFiltersPersistAndRefresh();
  void libraryReviewFiltersTrackRepairsAndPersist();
  void reviewAvailabilityClassifiesMissingPathsAndRuntime();
  void reviewUnavailableFilterRemainsAnUmbrella();
  void reviewAvailabilityRunsAsynchronouslyAndScalesToTenThousand();
  void reviewAvailabilityPreservesSupersededWork();
  void repairReviewPositionMovesToTheSameIndex();
  void libraryRepairRelocationPreviewRefusals();
  void libraryRepairRelocationUndoPersistsAndPreservesIndependentRepairs();
  void libraryRepairRelocationSetupFailureRollsBackBackupCopy();
  void metadataUpdatesOnlyInvalidateChangedRoles();
  void singleGameEventsDoNotWalkTheLibrary();
  void homeQueuePreservesIdentityAndStorage();
  void homeQueueCapacityAndRecovery();
  void recordingPreferenceMigration();
  void homeDiscoveryRespectsLibraryState();
  void homeRefreshOnlyReadsChangedGames();
  void completionWorkflowPersistsAtLibraryScale();
  void bulkOrganizationIsAtomicAndPreservesSelection();
  void backupArchiveRoundTripsAndRejectsInvalidContent();
  void backupSnapshotConsolidatesLegacyPersonalState();
  void backupDatabaseMergeReplaceAndRollback();
  void backupSettingsApplyAtomicallyAndKeepAccounts();
  void pauseUnfocusedSettingRoundTripsAndDefaultsOff();
  void discordPresenceSettingRoundTripsAndDefaultsOff();
  void backupPreservesIdentificationChoices();
  void backupIncludesCurrentPreferences();
  void themeLoadsSemanticColors();
  void themeFallsBackWithoutOmarchy();
  void themePicksReadableTextOnStatusFills();
  void themeFocusRingStandsOutOnEverySurface();
  void themeDestructiveFillStaysRedAndApartFromAccent();
  void themeReloadsWhenActiveFileChanges();
  void themeFollowsShellLauncherTransparency();
  void themeResolvesCompactTerminalPalette();
  void themeFallsBackAccentToTerminalBlue();
  void themeResolvesLegacySemanticNames();
  void themeFindsLegacyOmarchyLocation();
  void themeFollowsAtomicDirectoryReplacement();
  void themeUsesMachineLauncherOverride();
  void valveKeyValuesParsesNestedAndEscapedValues();
  void valveKeyValuesRejectsMalformedInput();
  void valveKeyValuesRejectsExcessiveNesting();
  void steamScannerImportsLibrariesAndCustomArtwork();
  void steamScannerImportsNonSteamShortcuts();
  void steamScannerRejectsLandscapeCoverFallbackAndImportsAchievements();
  void steamScannerSurvivesMissingLibrariesAndBrokenManifests();
  void steamProtonPrefixIsDerivedFromTheInstallPath();
  void steamModelPersistsFavoritesAndHiddenState();
  void steamModelSkipsUnchangedRescans();
  void steamModelKeepsGamesOnAnUnavailableLibrary();
  void steamModelMigratesVersionOneDatabase();
  void steamModelMigratesUnscopedOwnedGamesCache();
  void achievementModelLoadsLocalSteamCache();
  void steamAchievementApiParsesPlayerSchemaAndRarity();
  void steamAchievementApiClassifiesFailures();
  void steamOwnedGamesApiParsesLibraryAndPrivacy();
  void steamOwnedGamesRemainOptionalAndFilterByInstallation();
  void steamOwnedLibraryHandlesTwoThousandGames();
  void steamLauncherBuildsSafeUrls();
  void steamStartsInTheBackground();
  void lutrisScannerImportsOnlyLaunchableGames();
  void lutrisModelIsRepeatableAndPreservesLocalState();
  void malformedLutrisDataDoesNotReplaceCachedGames();
  void unifiedLibraryFiltersSourcesAndRoutesFavorites();
  void unifiedLibraryCanDisableSourcesAtRuntime();
  void customCoverPersistsAndResets();
  void artworkSlotsMigratePersistAndResetIndependently();
  void explicitLinksPersistAndPreserveInstallations();
  void launchActivityPersistsAndSortsExactly();
  void launchThatClosedRightAwayIsForgotten();
  void organizationPersistsAndFilters();
  void lutrisLauncherBuildsSafeCommands();
  void launcherTracksRunningGames();
  void launcherReportsGamesThatCloseRightAway();
  void launchLogKeepsNewestOutputUnderCap();
  void staleMangoConfigsAreSweptOnlyWhenUnused();
  void heroicScannerImportsEpicGogAndAmazon();
  void heroicOwnedLibrariesImportWithoutInstalledInventories();
  void heroicOwnedAvailabilityPersistsAndTracksUninstall();
  void heroicOwnedCacheFailuresKeepPreviousLibrary();
  void heroicEmptyStoreCachesDoNotBlockInstalledGogGames();
  void heroicEmptyStoreCachesPreserveOwnedGames();
  void heroicOwnedDuplicateRootsPreferInstalled();
  void heroicInstalledColumnMigratesExistingDatabase();
  void gogScannerImportsLooseInstallsAndConfinesLaunchTasks();
  void heroicModelIsRepeatableAndPreservesLocalState();
  void malformedHeroicDataDoesNotReplaceCachedGames();
  void heroicAndGogScanFailuresAreIsolated();
  void coldManagedGogFailureDoesNotImportDirectGames();
  void removingLastDirectGogGameClearsCache();
  void heroicLauncherBuildsSafeCommands();
  void gogLauncherBuildsSafeCommands();
  void faugusScannerImportsLaunchableGamesAndArtwork();
  void faugusModelIsRepeatableAndPreservesLocalState();
  void malformedFaugusDataDoesNotReplaceCachedGames();
  void faugusLauncherBuildsSafeCommands();
  void launcherRefreshesRunAsynchronously();
  void absentLaunchersPersistEmptySourcePaths();
  void retroArchScannerImportsPlaylistsArtworkAndRuntime();
  void retroArchScannerResolvesFlatpakPathsAndCoreNames();
  void retroArchModelIsRepeatableAndPreservesLocalState();
  void malformedRetroArchDataDoesNotReplaceCachedGames();
  void retroArchLauncherBuildsSafeCommands();
  void pcsx2ScannerImportsCacheGamesAndPlaytime();
  void pcsx2ModelIsRepeatableAndPreservesLocalState();
  void malformedPcsx2DataDoesNotReplaceCachedGames();
  void pcsx2UnifiedFilterShowsGames();
  void pcsx2LauncherBuildsSafeCommands();
  void ryujinxScannerImportsRomsMetadataAndPlaytime();
  void ryujinxScannerRejectsCorruptedDisplayTitles();
  void ryujinxScannerReadsNspTitleIdAndLocalCovers();
  void ryujinxScannerSkipsConfiguredAddOnsAndUpdates();
  void ryujinxModelIsRepeatableAndPreservesLocalState();
  void malformedRyujinxDataDoesNotReplaceCachedGames();
  void ryujinxLauncherBuildsSafeCommands();
  void shadps4ScannerImportsGamesAndArtwork();
  void shadps4ScannerSkipsPatches();
  void shadps4ScannerKeepsMergedPatchDumps();
  void shadps4ModelIsRepeatableAndPreservesLocalState();
  void malformedShadps4DataDoesNotReplaceCachedGames();
  void shadps4LauncherBuildsSafeCommands();
  void cemuScannerImportsTitlesAndPackages();
  void cemuScannerUsesTitleListCacheForPackages();
  void cemuScannerSkipsUpdatesAndDlc();
  void cemuModelIsRepeatableAndPreservesLocalState();
  void malformedCemuDataDoesNotReplaceCachedGames();
  void cemuLauncherBuildsSafeCommands();
  void processMatcherExtractsRomPaths();
  void windowTitlesAttributeFilePickerLoads();
  void attributionOutranksWindowTitles();
  void stoppedHeartbeatNeedsTheWindowToAgree();
  void melondsScannerReadsDsHeadersAndRefusesNonGames();
  void melondsModelCachesGamesAndKeepsThemWhenAScanFails();
  void melondsLauncherBuildsSafeCommands();
  void rpcs3ScannerImportsInstalledAndExternalGames();
  void rpcs3ModelCachesGamesAndResolvesSaves();
  void rpcs3LauncherBuildsSafeCommands();
  void ppssppScannerReadsPbpAndHomebrew();
  void ppssppModelCachesGamesAndResolvesSaves();
  void ppssppLauncherBuildsSafeCommands();
  void dolphinTimePlayedAttributesTheLoadedGame();
  void pcsx2EmulogAttributesTheLoadedGame();
  void discordPresenceFramesAndActivity();
  void discordPresenceTalksToADiscordSocket();
  void sessionRecorderPausesWhileUnfocused();
  void sessionRecorderPersistsObservedIntervals();
  void sessionPlaytimeReconcilesImportedAndRecorded();
  void deletingHistoryDoesNotSuppressLaterPlaytime();
  void aNewGameInTheSameProcessDoesNotInheritThePendingStop();
  void pendingClosesAreBoundedUnderAStorageFailure();
  void sessionInsertFailureDoesNotLoseTheSession();
  void sessionInsertFailureWithABackwardClockStillRecordsPlaytime();
  void statsReportRecordedPlayBesideLibraryTotals();
  void statsLimitFiguresToTheChosenPeriod();
  void statsSpreadPlayAcrossTheHoursItHappened();
  void statsSurviveOpenSessionsAndSparseMetadata();
  void statsCountStreaksReturnsAndFirstTimePlays();
  void statsReportAchievementsAndNameTheRecordedWindow();
  void largeStatsDatasetStaysBounded();
  void titleFlickerDoesNotFragmentASession();
  void verifiedRecordAdoptsATitleAttributedSession();
  void titleIndexRebuildsOnlyWhenACacheChanges();
  void shippedProfilesMatchCemuWua();
  void shippedProfilesMatchXenia();
  void shippedProfilesMatchLichii();
  void processDiscoveryStaysWithinCurrentUser();
  void sessionRecorderTracksExtendsAndClosesSessions();
  void sessionRecorderSeparatesGamesWithinOneProcess();
  void sessionRecorderSurvivesRestartsWithoutInventingTime();
  void sessionStoreMergesImportedAndTrackedPlaytime();
  void sessionStoreListsBoundedPerGameHistory();
  void sessionHistoryDeletesOnlyClosedSessionsOwnedByTheGame();
  void sessionDisplayTitlesEmulatorPaths();
  void sessionStopperVerifiesProcessIdentity();
  void sessionStoreReportsAndStopsLiveSessions();
  void launchFeedbackGuardsRepeatedRequests();
  void xeniaScannerImportsRecentTitlesAndDumps();
  void xeniaScannerNormalizesWinePaths();
  void xeniaScannerReadsBothTomlStringForms();
  void xeniaScannerMarksUnavailableRecentGames();
  void xeniaModelIsRepeatableAndPreservesLocalState();
  void xeniaLauncherBuildsSafeCommands();
  void xeniaLauncherRejectsMissingEmulator();
  void lichiiScannerReadsGameFoldersRecentFilesAndPlaytime();
  void lichiiScannerFollowsDeepScanAndReportsMissingFolders();
  void lichiiScannerNamesFilesThatOnlyCarryATitleId();
  void lichiiModelIsRepeatableAndPreservesLocalState();
  void lichiiLauncherBuildsSafeCommands();
  void lichiiLauncherFindsTheAppImageThroughItsDesktopEntry();
  void lichiiSettingStaysAutomaticUntilChosen();
  void gameLauncherEffectivePathMatchesPlanResolution();
  void xeniaLaunchForcesX11OnWayland();
  void consolePortalsGroupRetroArchRomsAndCanFlatten();
  void consolePortalsDoNotRebuildTheLibraryWhenCoversChange();
  void consolePortalsDoNotMergeDifferentFiles();
  void romFoldersMergeWithPlaylistsByCanonicalPath();
  void romFoldersKeepSeparateCopies();
  void rommCatalogMapsOnlySupportedConfinedLocalFiles();
  void malformedRommCatalogIsRejected();
  void cartridgeLaunchResolverPrefersPlaylistCoreThenStandalone();
  void libretroCoverUrlsAndCachePathsAreStable();
  void downloadedCoversSurviveARescan();
  void libretroCoverFailuresRemainRetryable();
  void gridMatchPrefersTheClosestYearAndRefusesTies();
  void retroArchLaunchLeavesHomeToTheGuide();
  void battleNetScannerImportsInstalledGamesAndArtwork();
  void battleNetScannerDiscoversKnownPrefixes();
  void battleNetScannerKeepsInstallsFromSeparatePrefixes();
  void battleNetModelIsRepeatableAndPreservesLocalState();
  void battleNetModelMigratesLegacyRowsSafely();
  void malformedBattleNetDataDoesNotReplaceCachedGames();
  void oversizedBattleNetDatabaseDoesNotReplaceCachedGames();
  void battleNetLauncherBuildsSafeCommands();
  void launcherReportsInvalidAndStaleTargets();
  void igdbApiBuildsSafeQueriesAndParsesInsights();
  void igdbInsightsLoadFromOfflineCache();
  void igdbRefreshIgnoresBackgroundCatalogWork();
  void retroAchievementsHasherAppliesHeaderStripRules();
  void retroAchievementsHasherReadsZipArchivedRoms();
  void retroAchievementsApiBuildsUrlsAndParsesResponses();
  void retroArchModelReadsCachedRetroAchievementsSummary();
  void retroAchievementsServiceClearsCacheOnAccountSwitch();
  void retroAchievementsServiceBlocksAccountSwitchWhileBusy();
  void stressLibraryContainsOneThousandGames();
  void settingsPersistReducedMotionAndCacheLimit();
  void motionFollowsSystemUnlessChosen();
  void textSizeFollowsSystemUnlessChosen();
  void settingsReportWriteFailuresAndRecover();
  void invalidMetadataResponseKeepsDataAndReportsFailure();
  void gogFoldersPersistAndHandleDisconnectedRoots();
  void manualGamesImportEditLaunchAndRemove();
  void nativePortCatalogMatchesConsoleGames();
  void desktopLaunchersRespectPrecedenceWithoutExecuting();
  void kytyScansConfiguredGamesAndPrefersWrappers();
  void nativePortsFindWrappersAndAppImages();
  void launcherGamesPreserveCacheAndLaunchSafely();
  void nativePortAdvisorSuggestsAndLinksOnce();
  void nativePortAdvisorAvoidsLaunchInspection();
  void nativePortsKeepSeparateHistoryForSharedExecutables();
  void launchKeysRoundTripAndResolveInstallations();
  void singleInstanceForwardsPlayAndQuitCommands();
  void singleInstanceSocketIsOwnerOnly();
  void singleInstanceRunsAloneWithoutRuntimeDir();
  void homeButtonSettingAndRetroArchMenuOverride();
  void sunshineIntegrationWritesOnlyItsOwnEntries();
  void secondInstanceRequestsActivation();
  void couchCursorFollowsInputMode();
  void virtualControllerConnectsAndMapsPrimaryButton();
  void textFieldsDeclareControllerEntry();
  void externalMetadataTextIsPlain();
  void markupTitleRendersLiterally();
  void countLabelsUseSingularForOne();
  void thousandGameSearchStaysResponsive();
  void openingAConsoleDoesNotHangTheLibrary();
  void consoleFilterKeepsOtherSourcesOut();
  void dolphinScannerReadsDiscHeadersAndLaunches();
  void dolphinModelIsRepeatableAndPreservesLocalState();
  void dreamcastFoldersBecomeAPortal();
  void consoleLayoutsPinAndExpand();
  void metadataMatchingKeepsPlatformsAndEditions();
  void ambiguousMetadataNeverUsesPopularity();
  void broadCatalogSearchRetriesExactTitle();
  void metadataWriteFailureIsRetryable();
  void coverCacheDecodesArtworkOnce();
  void sharedCoverBudgetProtectsReferencedArtwork();
  void precisePlaytimeSortsAndNotifies();
  void sessionWriteFailureKeepsOriginalBoundary();
  void artworkWriteBatchRollsBackAndRemainsPending();
  void metadataRecognizesProviderAliases();
  void regionalReleaseEvidence();
  void regionalCatalogRegressionMatrix();
  void metadataCacheProtectsReferencedAndPendingPortraits();
  void backupPlayHistoryHasSafeMergeAndRecorderGuard();
  void libraryOnlyResetsWhenGamesActuallyMove();
  void metadataCarriesReleaseCreditsGenresAndSummary();
  void metadataRefreshReplacesProviderFieldsAndPersists();
  void selectedMetadataStaysFirstInQueue();
  void explicitMetadataRefreshBypassesQueryCache();
  void sourceArtworkDoesNotDiscardDownloadedPortrait();
  void metadataHeroUsesProviderImageIds();
  void sessionRecoveryPreservesLiveProgress();
  void sessionDaemonRejectsDuplicateOwner();
  void privateStorageTightensExistingFolders();
  void privateStorageCoversNewDatabaseAndSettings();
  void sessionDaemonRetriesUnavailableStorage();
  void sessionBaselineHandlesFirstAndLateObservation();
  void coverSizesPersistIndependently();
  void controllerNavigationFollowsWindowFocus();
  void metadataPersistsRatingsAndPreservesCustomArt();
  void portraitBatchContinuesAndKeepsRatingTimestamp();
  void automaticLibraryPassCanBeTurnedOff();
  void artworkAliasesAndSharedIdentityRecoverMissingCovers();
  void portraitSelectionCompletesOnlyAfterSuccessfulSave();
  void unconfirmedGridSelectionIsDroppedOnARulesChange();
  void manualSearchFieldsSurviveMetadataUpdates();
  void metadataCatalogueSpellingsKeepIdentityBoundaries();
  void metadataAuditRecoversLiveCatalogueMatches();
  void igdbCoverFallbackRespectsPriorityAndFailures();
  void steamMissingCapsuleUsesIgdbFallback();
  void startupBenchmarkDoesNotActivateAnotherInstance();
  void probeEmbeddedArtwork();
  void probeNowPlayingStore();
  void switchTitleReaderReadsSyntheticDump();
  void zarchiveReaderAndTgaDecodeSyntheticArchive();
};

void CoreTests::mockLibraryIsDeterministic() {
  MockGameModel games;

  QCOMPARE(games.rowCount(), 100);
  QCOMPARE(games.get(0).value(QStringLiteral("title")).toString(), QStringLiteral("Aster Vale"));
  QCOMPARE(games.get(99).value(QStringLiteral("title")).toString(), QStringLiteral("Wild Orbit 4"));
  QVERIFY(games.get(0).value(QStringLiteral("favorite")).toBool());
}

void CoreTests::libraryFiltersByModeAndSearch() {
  MockGameModel games;
  LibraryFilterModel library;
  library.setSourceModel(&games);

  QCOMPARE(library.rowCount(), 100);

  library.setMode(LibraryFilterModel::Mode::Favorites);
  QCOMPARE(library.rowCount(), 13);

  library.setMode(LibraryFilterModel::Mode::Recent);
  QCOMPARE(library.rowCount(), 13);

  library.setMode(LibraryFilterModel::Mode::All);
  library.setSearchText(QStringLiteral("Aster Vale"));
  QCOMPARE(library.rowCount(), 4);
  QCOMPARE(library.get(0).value(QStringLiteral("title")).toString(), QStringLiteral("Aster Vale"));
}

// Launcher titles carry trademark signs, accents, curly quotes and punctuation nobody
// types, and people rarely type the words in the title's own order.
void CoreTests::librarySearchFindsTitlesTheWayPeopleTypeThem() {
  const QStringList titles{
      QStringLiteral("DARK SOULS\u2122 III"),
      QStringLiteral("HITMAN\u2122 2"),
      QStringLiteral("Sid Meier\u2019s Civilization\u00AE VI"),
      QStringLiteral("Marvel\u2019s Spider-Man Remastered"),
      QStringLiteral("Pok\u00E9mon Snap"),
      QStringLiteral("The Legend of Zelda: Breath of the Wild"),
      QStringLiteral("Half-Life 2"),
      QStringLiteral("Portal"),
  };
  QVector<StatsGame> games;
  for (const QString& title : titles)
    games.append({.title = title, .source = QStringLiteral("Steam"), .system = {},
                  .appId = QString::number(games.size() + 1), .path = {}, .genres = {}});
  StatsSourceModel source(games);
  LibraryFilterModel library;
  library.setSourceModel(&source);
  QCOMPARE(library.rowCount(), titles.size());

  const auto found = [&library](const QString& query) {
    library.setSearchText(query);
    QStringList result;
    for (int row = 0; row < library.rowCount(); ++row)
      result.append(library.get(row).value(QStringLiteral("title")).toString());
    return result;
  };
  const auto only = [&](const QString& query, const QString& title) {
    const QStringList result = found(query);
    if (result != QStringList{title})
      qWarning().noquote() << "search" << query << "found" << result;
    return result == QStringList{title};
  };
  QVERIFY(only(QStringLiteral("dark souls iii"), titles.at(0)));
  QVERIFY(only(QStringLiteral("hitman 2"), titles.at(1)));
  QVERIFY(only(QStringLiteral("civilization vi"), titles.at(2)));
  QVERIFY(only(QStringLiteral("sid meier's"), titles.at(2)));
  QVERIFY(only(QStringLiteral("spiderman"), titles.at(3)));
  QVERIFY(only(QStringLiteral("spider man"), titles.at(3)));
  QVERIFY(only(QStringLiteral("Spider-Man"), titles.at(3)));
  QVERIFY(only(QStringLiteral("marvel's"), titles.at(3)));
  QVERIFY(only(QStringLiteral("marvels"), titles.at(3)));
  QVERIFY(only(QStringLiteral("pokemon"), titles.at(4)));
  QVERIFY(only(QStringLiteral("POK\u00C9MON"), titles.at(4)));
  // Words match in any order, and every one has to be there.
  QVERIFY(only(QStringLiteral("zelda breath"), titles.at(5)));
  QVERIFY(only(QStringLiteral("wild  zelda"), titles.at(5)));
  QVERIFY(found(QStringLiteral("zelda portal")).isEmpty());
  // Punctuation inside a typed word splits it, as it does in a title.
  QVERIFY(only(QStringLiteral("zelda:breath"), titles.at(5)));
  QVERIFY(only(QStringLiteral("zelda,wild"), titles.at(5)));
  QVERIFY(found(QStringLiteral("zelda:portal")).isEmpty());
  QVERIFY(only(QStringLiteral("half life"), titles.at(6)));
  QVERIFY(only(QStringLiteral("halflife"), titles.at(6)));
  // Stray punctuation between words is not a word of its own.
  QVERIFY(only(QStringLiteral("half - life"), titles.at(6)));
  // The trademark sign is dropped, not spelled out as the letters TM.
  QVERIFY(found(QStringLiteral("soulstm")).isEmpty());
  // A query of punctuation alone still looks for what was typed.
  QCOMPARE(found(QStringLiteral(":")), QStringList{titles.at(5)});
  QCOMPARE(found({}).size(), titles.size());
}

// Recent used to be every game ever played, in the library's sort order, which for a
// Steam library is most of it listed by title.
void CoreTests::recentListsTheLastGamesPlayedNewestFirst() {
  // 66 of these have been played: the first eight and every seventeenth after them,
  // each one a second earlier than the one before.
  MockGameModel games(nullptr, 1000);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QSignalSpy sortChanged(&library, &LibraryFilterModel::sortModeChanged);
  const auto appId = [&library](int row) {
    return library.get(row).value(QStringLiteral("appId")).toString();
  };

  library.setMode(LibraryFilterModel::Mode::Recent);
  QCOMPARE(library.rowCount(), 50);
  qint64 previous = std::numeric_limits<qint64>::max();
  for (int row = 0; row < library.rowCount(); ++row) {
    const qint64 lastPlayed = library.get(row).value(QStringLiteral("lastPlayed")).toLongLong();
    QVERIFY2(lastPlayed > 0 && lastPlayed < previous, qPrintable(appId(row)));
    previous = lastPlayed;
  }
  QCOMPARE(appId(0), QStringLiteral("demo-0"));
  QCOMPARE(appId(8), QStringLiteral("demo-17"));
  QCOMPARE(appId(49), QStringLiteral("demo-714"));

  // A search or another filter narrows those games. It does not reach further back.
  library.setSearchText(QStringLiteral("Aster Vale"));
  QVERIFY(library.rowCount() > 0);
  for (int row = 0; row < library.rowCount(); ++row)
    QVERIFY(library.get(row).value(QStringLiteral("lastPlayed")).toLongLong() >= previous);
  library.setSearchText({});

  // The order belongs to Recent. The library keeps the sort it had, and nothing was saved.
  QCOMPARE(library.sortMode(), LibraryFilterModel::SortMode::Title);
  QCOMPARE(sortChanged.size(), 0);
  library.setMode(LibraryFilterModel::Mode::All);
  QCOMPARE(library.rowCount(), 1000);
  for (int row = 1; row < 40; ++row)
    QVERIFY(library.get(row - 1).value(QStringLiteral("title")).toString().localeAwareCompare(
                library.get(row).value(QStringLiteral("title")).toString()) <= 0);

  // A saved view that asks for Recent opens in the same order.
  QVariantMap state = library.filterState();
  state.insert(QStringLiteral("mode"), int(LibraryFilterModel::Mode::Recent));
  QVERIFY(library.applyFilterState(state));
  QCOMPARE(library.rowCount(), 50);
  QCOMPARE(appId(0), QStringLiteral("demo-0"));
  QCOMPARE(appId(49), QStringLiteral("demo-714"));
}

// A playtime refresh reports the played time of every game of a source, one row at a time.
// Only Recent filters on it, and it looks at the rows once for the whole refresh.
void CoreTests::playedTimesRefilterOnlyRecentAndOnceABatch() {
  QStandardItemModel games;
  games.setItemRoleNames(GameRoles::names());
  for (int row = 0; row < 60; ++row) {
    auto* game = new QStandardItem;
    game->setData(QStringLiteral("Game %1").arg(row, 2, 10, QLatin1Char('0')), GameRoles::Title);
    game->setData(QStringLiteral("game-%1").arg(row), GameRoles::AppId);
    game->setData(row < 55 ? qint64(1000 + row) : qint64(0), GameRoles::LastPlayed);
    games.appendRow(game);
  }
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QSignalSpy refiltered(&library, &LibraryFilterModel::metadataOptionsChanged);
  const auto appId = [&library](int row) {
    return library.get(row).value(QStringLiteral("appId")).toString();
  };

  // Outside Recent a played time changes nothing that is filtered.
  for (int row = 0; row < 60; ++row)
    games.item(row)->setData(qint64(2000 + row), GameRoles::LastPlayed);
  QCoreApplication::processEvents();
  QCOMPARE(refiltered.size(), 0);
  QCOMPARE(library.rowCount(), 60);

  library.setMode(LibraryFilterModel::Mode::Recent);
  QCOMPARE(library.rowCount(), 50);
  QCOMPARE(appId(0), QStringLiteral("game-59"));
  refiltered.clear();
  // A game that had dropped out of Recent is played again and comes back first, after one
  // look at the rows for the whole batch of 60 updates.
  QSignalSpy updates(&games, &QAbstractItemModel::dataChanged);
  for (int row = 0; row < 60; ++row)
    games.item(row)->setData(qint64(row == 0 ? 9000 : 3000 + row), GameRoles::LastPlayed);
  QCOMPARE(updates.size(), 60);
  QCOMPARE(refiltered.size(), 0);
  QCoreApplication::processEvents();
  QCOMPARE(refiltered.size(), 1);
  QCOMPARE(library.rowCount(), 50);
  QCOMPARE(appId(0), QStringLiteral("game-0"));
  QCOMPARE(appId(49), QStringLiteral("game-11"));
}

void CoreTests::changingSourceLeavesConsoleDrillIn() {
  MockGameModel games;
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setConsolePortalsEnabled(true);
  library.setConsoleFilter(QStringLiteral("snes"));
  QCOMPARE(library.consoleFilter(), QStringLiteral("snes"));
  QCOMPARE(library.consoleTitle(), QStringLiteral("Super Nintendo"));
  library.setSourceFilter(QStringLiteral("Steam"));
  QVERIFY(library.consoleFilter().isEmpty());
  QVERIFY(library.consoleTitle().isEmpty());
}

void CoreTests::themeLoadsSemanticColors() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString current = stateHome + QStringLiteral("/omarchy/current");
  writeFile(current + QStringLiteral("/theme/colors.toml"), sampleTheme());
  writeFile(current + QStringLiteral("/theme.name"), "tokyo-night\n");

  OmarchyTheme theme(stateHome, configHome);

  QVERIFY(theme.omarchyAvailable());
  QCOMPARE(theme.themeName(), QStringLiteral("Tokyo Night"));
  QCOMPARE(theme.accent(), QColor(QStringLiteral("#7aa2f7")));
  QCOMPARE(theme.darkerBackground(), QColor(QStringLiteral("#0e0e14")));
  QVERIFY(theme.mutedText().isValid());
  // Both fixtures have a theme-provided dark foreground below the 4.5:1 reading target.
  QCOMPARE(theme.mutedText(), theme.lightForeground());

  OmarchyTheme light(QStringLiteral(OMAKADE_FIXTURE_DIR) + QStringLiteral("/light-state"),
                     configHome);
  QVERIFY(light.omarchyAvailable());
  QCOMPARE(light.mutedText(), light.lightForeground());
}

void CoreTests::themeFallsBackWithoutOmarchy() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  OmarchyTheme theme(directory.path() + QStringLiteral("/state"),
                     directory.path() + QStringLiteral("/config"));

  QVERIFY(!theme.omarchyAvailable());
  QCOMPARE(theme.themeName(), QStringLiteral("Omakade Dark"));
  QVERIFY(theme.background().isValid());
  QVERIFY(theme.foreground().isValid());
}

void CoreTests::themePicksReadableTextOnStatusFills() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString tokyoState = directory.path() + QStringLiteral("/tokyo");
  writeFile(tokyoState + QStringLiteral("/omarchy/current/theme/colors.toml"), sampleTheme());
  // Catppuccin Latte, where the old pills drew dark text on a mid blue fill.
  const QString latteState = directory.path() + QStringLiteral("/latte");
  writeFile(latteState + QStringLiteral("/omarchy/current/theme/colors.toml"),
            "mode = \"light\"\naccent = \"#1e66f5\"\n"
            "background = \"#eff1f5\"\ndark_background = \"#e3e4e8\"\n"
            "darker_background = \"#d7d8dc\"\nlighter_background = \"#dce0e8\"\n"
            "foreground = \"#4c4f69\"\ndark_foreground = \"#9ca0b0\"\n"
            "light_foreground = \"#5c5f77\"\nbright_foreground = \"#4c4f69\"\n"
            "yellow = \"#df8e1d\"\ngreen = \"#40a02b\"\n");

  OmarchyTheme fallback(directory.path() + QStringLiteral("/none"), configHome);
  OmarchyTheme tokyo(tokyoState, configHome);
  OmarchyTheme latte(latteState, configHome);
  OmarchyTheme light(QStringLiteral(OMAKADE_FIXTURE_DIR) + QStringLiteral("/light-state"),
                     configHome);
  QVERIFY(latte.omarchyAvailable());

  for (const OmarchyTheme* theme : {&fallback, &tokyo, &latte, &light}) {
    // The status pill fills used by library cards.
    for (const QColor& fill :
         {theme->green(), theme->accent(), theme->yellow(), theme->darkerBackground()}) {
      QVERIFY2(OmarchyTheme::contrastRatio(theme->readableOn(fill), fill) >= 4.5,
               qPrintable(theme->themeName() + QStringLiteral(" ") + fill.name()));
    }
    // Any opaque fill a theme could supply gets AA text.
    for (int red = 0; red <= 255; red += 15) {
      for (int green = 0; green <= 255; green += 15) {
        for (int blue = 0; blue <= 255; blue += 15) {
          const QColor fill(red, green, blue);
          QVERIFY2(OmarchyTheme::contrastRatio(theme->readableOn(fill), fill) >= 4.5,
                   qPrintable(fill.name()));
        }
      }
    }
  }

  // Theme colors are kept when they are readable.
  QCOMPARE(tokyo.readableOn(tokyo.accent()), tokyo.darkerBackground());
  QCOMPARE(tokyo.readableOn(tokyo.darkerBackground()), tokyo.brightForeground());
  // Latte's dark foreground is unreadable on its blue accent, so the label turns white.
  QVERIFY(OmarchyTheme::contrastRatio(latte.brightForeground(), latte.accent()) < 4.5);
  QCOMPARE(latte.readableOn(latte.accent()), QColor(Qt::white));
  // Translucent input is judged as the opaque fill it came from.
  QColor translucent = tokyo.accent();
  translucent.setAlphaF(0.5);
  QCOMPARE(tokyo.readableOn(translucent), tokyo.darkerBackground());
}

void CoreTests::themeDestructiveFillStaysRedAndApartFromAccent() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString configHome = directory.path() + QStringLiteral("/config");
  // Accent and red from shipped Omarchy themes, including ones whose red is green, blue, grey
  // or nearly the accent.
  struct Palette {
    const char* name;
    QByteArray accent;
    QByteArray red;
    bool keepsThemeRed;
  };
  const QList<Palette> palettes = {
      {"tokyo-night", "#7aa2f7", "#f7768e", true},   {"catppuccin", "#89b4fa", "#f38ba8", true},
      {"rose-pine", "#56949f", "#b4637a", true},     {"retro-82", "#faa968", "#f85525", true},
      {"hackerman", "#82FB9C", "#50f872", false},    {"lumon", "#8bc9eb", "#4d86b0", false},
      {"vantablack", "#8d8d8d", "#a4a4a4", false},   {"solitude", "#798186", "#565d60", false},
      {"last-horizon", "#b59790", "#c38b7b", false}, {"ristretto", "#f38d70", "#fd6883", false},
      {"lupine", "#3264eb", "#c900c4", false},
  };
  const auto apart = [](const QColor& a, const QColor& b) {
    return std::abs(a.redF() - b.redF()) + std::abs(a.greenF() - b.greenF()) +
           std::abs(a.blueF() - b.blueF());
  };
  for (const Palette& palette : palettes) {
    const QString state = directory.path() + QStringLiteral("/") + QLatin1String(palette.name);
    QByteArray colors = sampleTheme(palette.accent);
    colors.replace("red = \"#f7768e\"", "red = \"" + palette.red + "\"");
    writeFile(state + QStringLiteral("/omarchy/current/theme/colors.toml"), colors);
    OmarchyTheme theme(state, configHome);
    const QColor fill = theme.destructive();
    const QColor hsv = fill.toHsv();
    const QString context = QLatin1String(palette.name) + QStringLiteral(" ") + fill.name();
    QVERIFY2(hsv.hsvHue() <= 25 || hsv.hsvHue() >= 335, qPrintable(context));
    QVERIFY2(hsv.hsvSaturationF() >= 0.4, qPrintable(context));
    QVERIFY2(apart(fill, theme.accent()) >= 0.45, qPrintable(context));
    QVERIFY2(OmarchyTheme::contrastRatio(theme.readableOn(fill), fill) >= 4.5, qPrintable(context));
    QCOMPARE(fill == QColor(QString::fromLatin1(palette.red)), palette.keepsThemeRed);
  }

  // A red accent keeps whichever red stands further from it.
  const QString redAccent = directory.path() + QStringLiteral("/red-accent");
  QByteArray colors = sampleTheme("#d8403c");
  colors.replace("red = \"#f7768e\"", "red = \"#e05050\"");
  writeFile(redAccent + QStringLiteral("/omarchy/current/theme/colors.toml"), colors);
  OmarchyTheme theme(redAccent, configHome);
  QCOMPARE(theme.destructive(), QColor(QStringLiteral("#e05050")));
}

void CoreTests::themeFocusRingStandsOutOnEverySurface() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString tokyoState = directory.path() + QStringLiteral("/tokyo");
  writeFile(tokyoState + QStringLiteral("/omarchy/current/theme/colors.toml"), sampleTheme());
  const QString latteState = directory.path() + QStringLiteral("/latte");
  writeFile(latteState + QStringLiteral("/omarchy/current/theme/colors.toml"),
            "mode = \"light\"\naccent = \"#1e66f5\"\n"
            "background = \"#eff1f5\"\ndark_background = \"#e3e4e8\"\n"
            "darker_background = \"#d7d8dc\"\nlighter_background = \"#dce0e8\"\n"
            "foreground = \"#4c4f69\"\ndark_foreground = \"#9ca0b0\"\n"
            "light_foreground = \"#5c5f77\"\nbright_foreground = \"#4c4f69\"\n");
  // A muted accent that sits close to its own surfaces, as some themes ship.
  const QString dimState = directory.path() + QStringLiteral("/dim");
  writeFile(dimState + QStringLiteral("/omarchy/current/theme/colors.toml"),
            "accent = \"#3b4252\"\nbackground = \"#2e3440\"\n"
            "dark_background = \"#272c36\"\ndarker_background = \"#20242c\"\n"
            "foreground = \"#d8dee9\"\nbright_foreground = \"#eceff4\"\n");

  OmarchyTheme fallback(directory.path() + QStringLiteral("/none"), configHome);
  OmarchyTheme tokyo(tokyoState, configHome);
  OmarchyTheme latte(latteState, configHome);
  OmarchyTheme dim(dimState, configHome);
  OmarchyTheme light(QStringLiteral(OMAKADE_FIXTURE_DIR) + QStringLiteral("/light-state"),
                     configHome);
  QVERIFY(dim.omarchyAvailable());

  for (const OmarchyTheme* theme : {&fallback, &tokyo, &latte, &dim, &light}) {
    const QColor ring = theme->focusRing();
    QCOMPARE(theme->property("focusRing").value<QColor>(), ring);
    for (const QColor& surface :
         {theme->background(), theme->darkBackground(), theme->darkerBackground()}) {
      QVERIFY2(OmarchyTheme::contrastRatio(ring, surface) >= 3.0,
               qPrintable(theme->themeName() + QStringLiteral(" ") + ring.name() +
                          QStringLiteral(" on ") + surface.name()));
    }
  }
  // A readable accent stays the ring color; a dim one gives way to the theme's bright text.
  QCOMPARE(tokyo.focusRing(), tokyo.accent());
  QCOMPARE(latte.focusRing(), latte.accent());
  QVERIFY(OmarchyTheme::contrastRatio(dim.accent(), dim.background()) < 3.0);
  QCOMPARE(dim.focusRing(), dim.brightForeground());
}

void CoreTests::themeReloadsWhenActiveFileChanges() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());

  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString colors = stateHome + QStringLiteral("/omarchy/current/theme/colors.toml");
  writeFile(colors, sampleTheme());

  OmarchyTheme theme(stateHome, configHome);
  QSignalSpy changes(&theme, &OmarchyTheme::themeChanged);
  writeFile(colors, sampleTheme("#ff0000"));

  QTRY_COMPARE_WITH_TIMEOUT(theme.accent(), QColor(QStringLiteral("#ff0000")), 1500);
  QVERIFY(!changes.isEmpty());
}

void CoreTests::themeFollowsShellLauncherTransparency() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString themeRoot = stateHome + QStringLiteral("/omarchy/current/theme");
  writeFile(themeRoot + QStringLiteral("/colors.toml"), sampleTheme());
  const QString shell = themeRoot + QStringLiteral("/shell.toml");
  writeFile(shell, "[bar]\nbackground-alpha = 1.0\n[launcher]\nbackground-alpha = 0.63\n");

  OmarchyTheme theme(stateHome, configHome);
  QCOMPARE(theme.surfaceAlpha(), 0.63);
  writeFile(shell, "[launcher]\nbackground-alpha = 0.91\n");
  QTRY_COMPARE_WITH_TIMEOUT(theme.surfaceAlpha(), 0.91, 1500);
  writeFile(shell, "[launcher]\nbackground-alpha = 1.0\n");
  QTRY_COMPARE_WITH_TIMEOUT(theme.surfaceAlpha(), 1.0, 1500);
}

void CoreTests::themeResolvesCompactTerminalPalette() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  writeFile(stateHome + QStringLiteral("/omarchy/current/theme/colors.toml"),
            "accent = \"#589df6\"\nselection = \"#b5d5ff\"\n"
            "background = \"#1d2837\"\nforeground = \"#ffffff\"\n"
            "color0 = \"#000000\"\ncolor1 = \"#f9555f\"\n"
            "color2 = \"#21b089\"\ncolor3 = \"#fef02a\"\n"
            "color4 = \"#589df6\"\ncolor5 = \"#944d95\"\n"
            "color6 = \"#1f9ee7\"\ncolor7 = \"#bbbbbb\"\n"
            "color8 = \"#555555\"\ncolor9 = \"#fa8c8f\"\n"
            "color10 = \"#35bb9a\"\ncolor11 = \"#ffff55\"\n"
            "color12 = \"#589df6\"\ncolor13 = \"#e75699\"\n"
            "color14 = \"#3979bc\"\ncolor15 = \"#ffffff\"\n");

  OmarchyTheme theme(stateHome, configHome);
  QVERIFY(theme.omarchyAvailable());
  QCOMPARE(theme.mode(), QStringLiteral("dark"));
  QCOMPARE(theme.accent(), QColor(QStringLiteral("#589df6")));
  QCOMPARE(theme.selection(), QColor(QStringLiteral("#b5d5ff")));
  QCOMPARE(theme.background(), QColor(QStringLiteral("#1d2837")));
  QCOMPARE(theme.darkBackground(), QColor(QStringLiteral("#161e29")));
  QCOMPARE(theme.darkerBackground(), QColor(QStringLiteral("#0f141c")));
  QCOMPARE(theme.lighterBackground(), QColor(QStringLiteral("#1d2837")));
  QCOMPARE(theme.darkForeground(), QColor(QStringLiteral("#555555")));
  QCOMPARE(theme.lightForeground(), QColor(QStringLiteral("#ffffff")));
  QCOMPARE(theme.brightForeground(), QColor(QStringLiteral("#ffffff")));
  QCOMPARE(theme.muted(), QColor(QStringLiteral("#555555")));
  QCOMPARE(theme.red(), QColor(QStringLiteral("#f9555f")));
  QCOMPARE(theme.green(), QColor(QStringLiteral("#21b089")));
  QCOMPARE(theme.yellow(), QColor(QStringLiteral("#fef02a")));
  QCOMPARE(theme.blue(), QColor(QStringLiteral("#589df6")));
}

void CoreTests::themeFallsBackAccentToTerminalBlue() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  writeFile(stateHome + QStringLiteral("/omarchy/current/theme/colors.toml"),
            "background = \"#16181d\"\nforeground = \"#c5c5d2\"\ncolor4 = \"#6c9ef8\"\n");

  OmarchyTheme theme(stateHome, configHome);
  QVERIFY(theme.omarchyAvailable());
  QCOMPARE(theme.accent(), QColor(QStringLiteral("#6c9ef8")));
}

void CoreTests::themeResolvesLegacySemanticNames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  writeFile(stateHome + QStringLiteral("/omarchy/current/theme/colors.toml"),
            "mode = \"dark\"\naccent = \"#fcef0c\"\n"
            "bg = \"#1b1d1e\"\ndark_bg = \"#353738\"\n"
            "darker_bg = \"#1a1b1c\"\nlighter_bg = \"#1b1d1e\"\n"
            "fg = \"#a7a8a3\"\ndark_fg = \"#8a8c89\"\n"
            "light_fg = \"#c5c5be\"\nbright_fg = \"#dadad5\"\n");

  OmarchyTheme theme(stateHome, configHome);
  QVERIFY(theme.omarchyAvailable());
  QCOMPARE(theme.background(), QColor(QStringLiteral("#1b1d1e")));
  QCOMPARE(theme.darkBackground(), QColor(QStringLiteral("#353738")));
  QCOMPARE(theme.darkerBackground(), QColor(QStringLiteral("#1a1b1c")));
  QCOMPARE(theme.lighterBackground(), QColor(QStringLiteral("#1b1d1e")));
  QCOMPARE(theme.foreground(), QColor(QStringLiteral("#a7a8a3")));
  QCOMPARE(theme.darkForeground(), QColor(QStringLiteral("#8a8c89")));
  QCOMPARE(theme.lightForeground(), QColor(QStringLiteral("#c5c5be")));
  QCOMPARE(theme.brightForeground(), QColor(QStringLiteral("#dadad5")));
}

void CoreTests::themeFindsLegacyOmarchyLocation() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString current = configHome + QStringLiteral("/omarchy/current");
  writeFile(current + QStringLiteral("/theme/colors.toml"),
            "background = \"#202040\"\nforeground = \"#eeeeff\"\naccent = \"#6060ff\"\n");
  writeFile(current + QStringLiteral("/theme.name"), "legacy-blue\n");

  OmarchyTheme theme(stateHome, configHome);
  QVERIFY(theme.omarchyAvailable());
  QCOMPARE(theme.themeName(), QStringLiteral("Legacy Blue"));
  QCOMPARE(theme.background(), QColor(QStringLiteral("#202040")));
  QCOMPARE(theme.accent(), QColor(QStringLiteral("#6060ff")));
}

void CoreTests::themeFollowsAtomicDirectoryReplacement() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString root = stateHome + QStringLiteral("/omarchy/current");
  writeFile(root + QStringLiteral("/theme/colors.toml"),
            "background = \"#101020\"\nforeground = \"#eeeeff\"\n");

  OmarchyTheme theme(stateHome, configHome);
  QCOMPARE(theme.background(), QColor(QStringLiteral("#101020")));

  writeFile(root + QStringLiteral("/next-theme/colors.toml"),
            "background = \"#302010\"\nforeground = \"#fff0ee\"\n");
  QVERIFY(QDir(root + QStringLiteral("/theme")).removeRecursively());
  QVERIFY(QDir(root).rename(QStringLiteral("next-theme"), QStringLiteral("theme")));
  QTRY_COMPARE_WITH_TIMEOUT(theme.background(), QColor(QStringLiteral("#302010")), 1500);
}

void CoreTests::themeUsesMachineLauncherOverride() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString stateHome = directory.path() + QStringLiteral("/state");
  const QString configHome = directory.path() + QStringLiteral("/config");
  const QString themeRoot = stateHome + QStringLiteral("/omarchy/current/theme");
  writeFile(themeRoot + QStringLiteral("/colors.toml"), sampleTheme());
  writeFile(themeRoot + QStringLiteral("/shell.toml"), "[launcher]\nbackground-alpha = 0.73\n");
  const QString userShell = configHome + QStringLiteral("/omarchy/shell.toml");
  writeFile(userShell, "[launcher]\nbackground-alpha = 0.91\n");

  OmarchyTheme theme(stateHome, configHome);
  QCOMPARE(theme.surfaceAlpha(), 0.91);

  writeFile(userShell, "[launcher]\nbackground-alpha = 0.64\n");
  QTRY_COMPARE_WITH_TIMEOUT(theme.surfaceAlpha(), 0.64, 1500);

  QVERIFY(QFile::remove(userShell));
  QTRY_COMPARE_WITH_TIMEOUT(theme.surfaceAlpha(), 0.73, 1500);
}

void CoreTests::valveKeyValuesParsesNestedAndEscapedValues() {
  ValveKeyValues values;
  QString error;
  QVERIFY(ValveKeyValuesParser::parse(
      "// comment\n\"Root\" { \"name\" \"A \\\"quoted\\\" game\" \"path\" "
      "\"/games/library\" \"label\" \"\" }",
      &values, &error));
  QVERIFY2(error.isEmpty(), qPrintable(error));
  const ValveKeyValues* root = values.object(QStringLiteral("root"));
  QVERIFY(root != nullptr);
  QCOMPARE(root->value(QStringLiteral("NAME")), QStringLiteral("A \"quoted\" game"));
  QCOMPARE(root->value(QStringLiteral("path")), QStringLiteral("/games/library"));
  QCOMPARE(root->value(QStringLiteral("label")), QString());
}

void CoreTests::valveKeyValuesRejectsMalformedInput() {
  ValveKeyValues values;
  QString error;
  QVERIFY(!ValveKeyValuesParser::parse("\"Root\" { \"name\" \"unfinished\"", &values, &error));
  QVERIFY(!error.isEmpty());

  const QByteArray trailing = sampleShortcutsVdf("/icon.png") + QByteArray(1, 0x01);
  QVERIFY(!ValveKeyValuesParser::parseBinary(trailing, &values, &error));
  QCOMPARE(error, QStringLiteral("Unexpected trailing data"));
}

void CoreTests::valveKeyValuesRejectsExcessiveNesting() {
  QByteArray input;
  for (int depth = 0; depth < 129; ++depth) {
    input.append("\"key\" {");
  }
  input.append("\"value\" \"leaf\"");
  for (int depth = 0; depth < 129; ++depth) {
    input.append('}');
  }
  ValveKeyValues values;
  QString error;
  QVERIFY(!ValveKeyValuesParser::parse(input, &values, &error));
  QCOMPARE(error, QStringLiteral("Object nesting is too deep"));

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QFile oversized(directory.path() + QStringLiteral("/oversized.vdf"));
  QVERIFY(oversized.open(QIODevice::WriteOnly));
  QVERIFY(oversized.resize(64LL * 1024 * 1024 + 1));
  oversized.close();
  QVERIFY(!ValveKeyValuesParser::parseFile(oversized.fileName(), &values, &error));
  QCOMPARE(error, QStringLiteral("File is too large"));
}

void CoreTests::steamProtonPrefixIsDerivedFromTheInstallPath() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString library = directory.path() + QStringLiteral("/Library");
  const QString install = library + QStringLiteral("/steamapps/common/Frostpunk");
  QVERIFY(QDir().mkpath(install));
  const QString expected = library + QStringLiteral("/steamapps/compatdata/323190/pfx");

  // Steam only creates the prefix once the game has been run through Proton.
  QCOMPARE(SteamScanner::protonPrefixPath(install, QStringLiteral("323190")), expected);
  QVERIFY(SteamScanner::protonPrefix(install, QStringLiteral("323190")).isEmpty());
  QVERIFY(QDir().mkpath(expected));
  QCOMPARE(SteamScanner::protonPrefix(install, QStringLiteral("323190")), expected);

  // The app id becomes a path segment, so anything but digits derives nothing.
  QVERIFY(SteamScanner::protonPrefixPath(install, QStringLiteral("../../etc")).isEmpty());
  QVERIFY(SteamScanner::protonPrefixPath(install, QString()).isEmpty());
  QVERIFY(SteamScanner::protonPrefixPath(install, QStringLiteral("323190\n/etc")).isEmpty());
  QVERIFY(SteamScanner::protonPrefixPath(install, QStringLiteral("3231 90")).isEmpty());
  // Surrounding whitespace is trimmed before the digits are checked, because a
  // manifest value can carry a newline; the interior case above is still refused.
  QCOMPARE(SteamScanner::protonPrefixPath(install, QStringLiteral(" 323190\n")), expected);

  // A native install path is not inside a Steam library and has no prefix.
  QVERIFY(SteamScanner::protonPrefixPath(QStringLiteral("/games/native/Thing"),
                                         QStringLiteral("323190"))
              .isEmpty());
  // A second library on another disk derives against its own steamapps directory.
  const QString other = directory.path() + QStringLiteral("/Other Library");
  const QString otherInstall = other + QStringLiteral("/steamapps/common/Game");
  QVERIFY(QDir().mkpath(otherInstall));
  QCOMPARE(SteamScanner::protonPrefixPath(otherInstall, QStringLiteral("42")),
           other + QStringLiteral("/steamapps/compatdata/42/pfx"));
}

void CoreTests::steamScannerImportsLibrariesAndCustomArtwork() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Second Library");
  createSteamFixture(root, second);

  const SteamScanResult result = SteamScanner::scan({root});
  QCOMPARE(result.games.size(), 2);
  QCOMPARE(result.games.at(0).appId, QStringLiteral("10"));
  QCOMPARE(result.games.at(0).playtimeMinutes, 125);
  QVERIFY(result.games.at(0).coverPath.endsWith(QStringLiteral("10p.png")));
  QCOMPARE(result.games.at(1).appId, QStringLiteral("20"));
  QVERIFY(result.warnings.isEmpty());
}

void CoreTests::steamScannerImportsNonSteamShortcuts() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Second Library");
  createSteamFixture(root, second);

  const QString icon = directory.path() + QStringLiteral("/soulframe-icon.png");
  writeFile(icon, "icon");
  writeFile(root + QStringLiteral("/userdata/42/config/shortcuts.vdf"),
            sampleShortcutsVdf(icon.toUtf8()));
  writeFile(root + QStringLiteral("/userdata/42/config/grid/3236138358p.png"), "shortcut cover");
  writeFile(root + QStringLiteral("/userdata/42/config/localconfig.vdf"),
            "\"UserLocalConfigStore\" { \"Software\" { \"Valve\" { \"Steam\" { \"apps\" { "
            "\"10\" { \"LastPlayed\" \"1700000000\" \"Playtime\" \"125\" } "
            "\"3236138358\" { \"LastPlayed\" \"1690000000\" \"Playtime\" \"954\" } } } } } }\n");

  ValveKeyValues parsed;
  QVERIFY(ValveKeyValuesParser::parseBinaryFile(
      root + QStringLiteral("/userdata/42/config/shortcuts.vdf"), &parsed));
  QCOMPARE(parsed.object(QStringLiteral("shortcuts"))->object(QStringLiteral("0"))
               ->value(QStringLiteral("AppName")),
           QStringLiteral("Soulframe"));

  const SteamScanResult result = SteamScanner::scan({root});
  QCOMPARE(result.games.size(), 3);
  const auto shortcut = std::find_if(result.games.cbegin(), result.games.cend(), [](const auto& game) {
    return game.appId == QStringLiteral("3236138358");
  });
  QVERIFY(shortcut != result.games.cend());
  QCOMPARE(shortcut->title, QStringLiteral("Soulframe"));
  QCOMPARE(shortcut->installDirectory, QStringLiteral("/games/Soulframe"));
  QCOMPARE(shortcut->playtimeMinutes, 954);
  QCOMPARE(shortcut->lastPlayed, 1700000001);
  QVERIFY(shortcut->coverPath.endsWith(QStringLiteral("3236138358p.png")));
  QVERIFY(result.warnings.isEmpty());
  QVERIFY(result.unreadableManifests.isEmpty());

  writeFile(root + QStringLiteral("/userdata/42/config/shortcuts.vdf"), "not a binary vdf");
  const SteamScanResult unreadable = SteamScanner::scan({root});
  QCOMPARE(unreadable.games.size(), 2);
  QCOMPARE(unreadable.unreadableManifests.size(), 1);
  QVERIFY(unreadable.unreadableManifests.constFirst().endsWith(QStringLiteral("shortcuts.vdf")));
  QVERIFY(unreadable.warnings.join(QLatin1Char('\n')).contains(QStringLiteral("shortcuts.vdf")));
}

void CoreTests::steamScannerRejectsLandscapeCoverFallbackAndImportsAchievements() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Second Library");
  createSteamFixture(root, second);

  const SteamScanResult result = SteamScanner::scan({root});
  QCOMPARE(result.games.at(0).achievementsUnlocked, 1);
  QCOMPARE(result.games.at(0).achievementsTotal, 2);
  QCOMPARE(result.games.at(0).achievements.size(), 2);
  QCOMPARE(result.games.at(0).achievements.at(0).title, QStringLiteral("First Win"));
  QVERIFY(result.games.at(1).coverPath.endsWith(QStringLiteral("library_capsule.jpg")));
  QVERIFY(result.games.at(1).heroPath.endsWith(QStringLiteral("library_hero.jpg")));
}

void CoreTests::steamScannerSurvivesMissingLibrariesAndBrokenManifests() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Second Library");
  const QString missing = directory.path() + QStringLiteral("/Unmounted Drive/SteamLibrary");
  createSteamFixture(root, second);
  writeFile(root + QStringLiteral("/config/libraryfolders.vdf"),
            QStringLiteral("\"libraryfolders\"\n{\n\"0\" { \"path\" \"%1\" }\n\"1\" { \"path\" "
                           "\"%2\" }\n\"2\" { \"path\" \"%3\" }\n}\n")
                .arg(root, second, missing)
                .toUtf8());
  writeFile(root + QStringLiteral("/steamapps/appmanifest_30.acf"), "\"AppState\" {");
  writeFile(root + QStringLiteral("/steamapps/appmanifest_40.acf"), "\"Other\" { }");

  // A stale library path or a manifest Steam is still writing must not empty the library.
  const SteamScanResult result = SteamScanner::scan({root});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 2);
  QCOMPARE(result.unreadableManifests.size(), 2);
  QCOMPARE(result.warnings.size(), 3);
  QVERIFY(result.warnings.join(QLatin1Char('\n')).contains(QStringLiteral("Unmounted Drive")));
  QCOMPARE(result.unavailableLibraries, QStringList{missing});
  QVERIFY(SteamScanner::isToolTitle(QStringLiteral("Proton 9.0 (Beta)")));
  QVERIFY(SteamScanner::isToolTitle(QStringLiteral("Steam Linux Runtime 3.0 (sniper)")));
  QVERIFY(!SteamScanner::isToolTitle(QStringLiteral("Protonic Blast")));

  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  SteamGameModel model(database);
  model.refreshFromRoots({root});
  QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Imported 2")));
  QVERIFY(model.errorText().contains(QStringLiteral("appmanifest_30.acf")));

  LibraryFilterModel library;
  library.setSourceModel(&model);
  QCOMPARE(library.indexOf(QStringLiteral("Steam"), QString{}, QStringLiteral("20")), 1);
  QCOMPARE(library.indexOf(QStringLiteral("Steam"), QString{}, QStringLiteral("999")), -1);
  QCOMPARE(library.indexOf(QStringLiteral("Lutris"), QString{}, QStringLiteral("20")), -1);
}

void CoreTests::steamModelPersistsFavoritesAndHiddenState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Library");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createSteamFixture(root, second);

  {
    SteamGameModel model(database);
    model.refreshFromRoots({root});
    QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
    QCOMPARE(model.rowCount(), 2);
    model.toggleFavorite(0);
    model.toggleHidden(1);
    LibraryFilterModel filtered;
    filtered.setSourceModel(&model);
    QCOMPARE(filtered.rowCount(), 1);
    filtered.setMode(LibraryFilterModel::Mode::Hidden);
    QCOMPARE(filtered.rowCount(), 1);
    writeFile(second + QStringLiteral("/steamapps/appmanifest_20.acf"), "\"AppState\" {");
    model.refreshFromRoots({root});
    QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
    // The unreadable manifest keeps its cached installation instead of freezing the scan.
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.statusText().startsWith(QStringLiteral("Imported 1")));
    QVERIFY(model.errorText().contains(QStringLiteral("appmanifest_20.acf")));
  }

  SteamGameModel reloaded(database);
  QCOMPARE(reloaded.rowCount(), 2);
  QVERIFY(reloaded.get(0).value(QStringLiteral("favorite")).toBool());
  QVERIFY(reloaded.get(1).value(QStringLiteral("hidden")).toBool());
}

void CoreTests::steamModelSkipsUnchangedRescans() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Library");
  createSteamFixture(root, second);

  SteamGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
  model.refreshFromRoots({root});
  QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
  QCOMPARE(model.rowCount(), 2);
  QCOMPARE(resets.count(), 1);

  // Steam touches manifests constantly while downloading. A rescan that finds the same
  // library must not rebuild the model or the database.
  model.refreshFromRoots({root});
  QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
  QCOMPARE(model.rowCount(), 2);
  QCOMPARE(resets.count(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Imported 2")));

  writeFile(second + QStringLiteral("/steamapps/appmanifest_30.acf"),
            manifest("30", "Day of Defeat", "Day of Defeat"));
  model.refreshFromRoots({root});
  QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
  QCOMPARE(model.rowCount(), 3);
  QCOMPARE(resets.count(), 2);
}

void CoreTests::steamModelKeepsGamesOnAnUnavailableLibrary() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  // Steam root discovery looks under HOME, so a source rescan finds only this fixture.
  const auto home = redirectVariable("HOME", directory.path().toUtf8());
  QString root = directory.path() + QStringLiteral("/.local/share/Steam");
  const QString second = directory.path() + QStringLiteral("/Drive/SteamLibrary");
  createSteamFixture(root, second);
  root = QFileInfo(root).canonicalFilePath();

  SteamGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  const auto scan = [&model, &root] {
    model.refreshFromRoots({root});
    QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
  };
  const auto game = [&model](const QString& appId) {
    for (int row = 0; row < model.rowCount(); ++row) {
      if (model.index(row).data(GameRoles::AppId).toString() == appId)
        return model.index(row);
    }
    return QModelIndex{};
  };
  scan();
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(!game(QStringLiteral("20")).data(GameRoles::StorageUnavailable).toBool());
  QVERIFY(model.unavailableLibraries().isEmpty());

  // Unplugging the drive keeps its game and reports the drive as disconnected.
  const QString unplugged = directory.path() + QStringLiteral("/Unplugged");
  QVERIFY(QDir().rename(directory.path() + QStringLiteral("/Drive"), unplugged));
  scan();
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(game(QStringLiteral("20")).data(GameRoles::Installed).toBool());
  QVERIFY(game(QStringLiteral("20")).data(GameRoles::StorageUnavailable).toBool());
  QVERIFY(!game(QStringLiteral("10")).data(GameRoles::StorageUnavailable).toBool());
  QCOMPARE(model.unavailableLibraries().size(), 1);
  const QVariantMap library = model.unavailableLibraries().constFirst().toMap();
  QCOMPARE(library.value(QStringLiteral("path")).toString(), second);
  QCOMPARE(library.value(QStringLiteral("games")).toInt(), 1);

  {
    // A restart with the drive still unplugged knows before its first scan finishes.
    SteamGameModel restarted(directory.path() + QStringLiteral("/omakade.sqlite3"));
    QCOMPARE(restarted.rowCount(), 2);
    for (int row = 0; row < restarted.rowCount(); ++row) {
      const QModelIndex index = restarted.index(row);
      QCOMPARE(index.data(GameRoles::StorageUnavailable).toBool(),
               index.data(GameRoles::AppId).toString() == QStringLiteral("20"));
    }
    QCOMPARE(restarted.unavailableLibraries().size(), 1);
  }

  UnifiedGameModel games(directory.path() + QStringLiteral("/unified.sqlite3"));
  games.addSourceModel(&model);
  QTRY_COMPARE_WITH_TIMEOUT(games.rowCount(), 2, 3000);
  const auto unifiedRow = [&games] {
    for (int row = 0; row < games.rowCount(); ++row) {
      if (games.data(games.index(row), GameRoles::AppId).toString() == QStringLiteral("20"))
        return row;
    }
    return -1;
  };
  QVERIFY(unifiedRow() >= 0);
  QTRY_VERIFY_WITH_TIMEOUT(
      games.reviewReasons(unifiedRow()).contains(QStringLiteral("missing-storage")), 4000);
  QVERIFY(!games.data(games.index(unifiedRow()), GameRoles::Installed).toBool());

  // Plugging it back in and rechecking the game rescans Steam and restores it as available.
  QVERIFY(QDir().rename(unplugged, directory.path() + QStringLiteral("/Drive")));
  games.recheckAvailability(
      {games.data(games.index(unifiedRow()), GameRoles::MetadataKey).toString()});
  QTRY_VERIFY_WITH_TIMEOUT(
      !game(QStringLiteral("20")).data(GameRoles::StorageUnavailable).toBool(), 4000);
  QTRY_VERIFY_WITH_TIMEOUT(!model.scanning(), 3000);
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(model.unavailableLibraries().isEmpty());
  QTRY_VERIFY_WITH_TIMEOUT(
      !games.reviewReasons(unifiedRow()).contains(QStringLiteral("missing-storage")), 4000);

  // An unreadable library is treated the same as an unplugged one.
  const QString steamapps = second + QStringLiteral("/steamapps");
  const QFile::Permissions permissions = QFile::permissions(steamapps);
  QVERIFY(QFile::setPermissions(steamapps, QFile::Permissions{}));
  if (!QFileInfo(steamapps).isReadable()) {
    scan();
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(game(QStringLiteral("20")).data(GameRoles::StorageUnavailable).toBool());
  }
  QVERIFY(QFile::setPermissions(steamapps, permissions));
  scan();
  QVERIFY(!game(QStringLiteral("20")).data(GameRoles::StorageUnavailable).toBool());

  // Uninstalling from a connected library still removes the game.
  QVERIFY(QFile::remove(steamapps + QStringLiteral("/appmanifest_20.acf")));
  scan();
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(!game(QStringLiteral("20")).isValid());

  // A library that is gone for good can be forgotten.
  writeFile(steamapps + QStringLiteral("/appmanifest_20.acf"),
            manifest("20", "Team Fortress Classic", "Team Fortress Classic"));
  scan();
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(!model.forgetLibrary(second));
  QVERIFY(QDir().rename(directory.path() + QStringLiteral("/Drive"), unplugged));
  scan();
  QCOMPARE(model.rowCount(), 2);
  QVERIFY(model.forgetLibrary(second));
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.unavailableLibraries().isEmpty());
  scan();
  QCOMPARE(model.rowCount(), 1);
}

void CoreTests::steamModelMigratesVersionOneDatabase() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  const QString setupConnection = QStringLiteral("migration-setup");
  {
    QSqlDatabase setup = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), setupConnection);
    setup.setDatabaseName(database);
    QVERIFY(setup.open());
    QSqlQuery query(setup);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE games (app_id TEXT PRIMARY KEY, title TEXT NOT NULL, favorite INTEGER NOT "
        "NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0)")));
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE installations (app_id TEXT PRIMARY KEY REFERENCES games(app_id), install_dir "
        "TEXT NOT NULL, library_path TEXT NOT NULL, manifest_path TEXT NOT NULL, cover_path TEXT, "
        "hero_path TEXT, logo_path TEXT, last_played INTEGER NOT NULL DEFAULT 0, playtime_minutes "
        "INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)")));
    QVERIFY(query.exec(QStringLiteral("CREATE TABLE source_state (source TEXT PRIMARY KEY, "
                                      "last_scan INTEGER, last_error TEXT)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO games VALUES('440', 'Team Fortress 2', 1, 1)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO installations VALUES('440', 'Team Fortress 2', '/games', '/manifests/440', "
        "'', '', '', 1700000000, 600, 1700000000)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO source_state VALUES('steam', 1700000000, '')")));
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 5")));
    setup.close();
  }
  QSqlDatabase::removeDatabase(setupConnection);

  SteamGameModel model(database);
  UnifiedGameModel unified(database);
  SteamGameModel reopened(database);
  QCOMPARE(reopened.rowCount(), 1);
  QCOMPARE(reopened.get(0).value(QStringLiteral("appId")).toString(), QStringLiteral("440"));
  QVERIFY(reopened.get(0).value(QStringLiteral("favorite")).toBool());
  QVERIFY(reopened.get(0).value(QStringLiteral("hidden")).toBool());
  const QString verifyConnection = QStringLiteral("migration-verify");
  {
    QSqlDatabase verify = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), verifyConnection);
    verify.setDatabaseName(database);
    QVERIFY(verify.open());
    QSqlQuery query(verify);
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 9);
    QVERIFY(query.exec(QStringLiteral(
        "SELECT paths FROM source_state WHERE source = 'steam'")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), QString{});
    QVERIFY(query.exec(
        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name IN "
                       "('achievement_summary', 'achievements')")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 2);
    QVERIFY(query.exec(
        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = "
                       "'game_insights'")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
    QVERIFY(query.exec(
        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = "
                       "'owned_games'")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
    QVERIFY(query.exec(
        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name IN "
                       "('artwork_overrides', 'game_link_members', 'launch_activity')")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 3);
    QVERIFY(query.exec(
        QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name IN "
                       "('game_organization', 'collections', 'collection_games')")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 3);
    verify.close();
  }
  QSqlDatabase::removeDatabase(verifyConnection);
}

void CoreTests::steamModelMigratesUnscopedOwnedGamesCache() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  const QString setupConnection = QStringLiteral("owned-migration-setup");
  {
    QSqlDatabase setup = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), setupConnection);
    setup.setDatabaseName(database);
    QVERIFY(setup.open());
    QSqlQuery query(setup);
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE games (app_id TEXT PRIMARY KEY, title TEXT NOT NULL, favorite INTEGER NOT "
        "NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0)")));
    QVERIFY(query.exec(QStringLiteral("INSERT INTO games VALUES('440', 'Team Fortress 2', 0, 0)")));
    QVERIFY(query.exec(QStringLiteral(
        "CREATE TABLE owned_games (app_id TEXT PRIMARY KEY REFERENCES games(app_id), "
        "playtime_minutes INTEGER NOT NULL DEFAULT 0, synced_at INTEGER NOT NULL)")));
    QVERIFY(query.exec(QStringLiteral("INSERT INTO owned_games VALUES('440', 600, 1700000000)")));
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 8")));
    setup.close();
  }
  QSqlDatabase::removeDatabase(setupConnection);

  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  settings.setSteamId(QStringLiteral("76561198000000000"));
  SteamGameModel model(database, &settings);
  QCOMPARE(model.rowCount(), 0);

  const QString verifyConnection = QStringLiteral("owned-migration-verify");
  {
    QSqlDatabase verify = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), verifyConnection);
    verify.setDatabaseName(database);
    QVERIFY(verify.open());
    QSqlQuery query(verify);
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 9);
    QVERIFY(query.exec(QStringLiteral("PRAGMA table_info(owned_games)")));
    bool hasSteamId = false;
    while (query.next()) {
      hasSteamId = hasSteamId || query.value(1).toString() == QStringLiteral("steam_id");
    }
    QVERIFY(hasSteamId);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM owned_games")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 0);
    verify.close();
  }
  QSqlDatabase::removeDatabase(verifyConnection);
}

void CoreTests::achievementModelLoadsLocalSteamCache() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/Steam");
  const QString second = directory.path() + QStringLiteral("/Library");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createSteamFixture(root, second);

  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  SteamGameModel games(database, &settings);
  games.refreshFromRoots({root});
  QTRY_VERIFY_WITH_TIMEOUT(!games.scanning(), 3000);
  QCOMPARE(games.get(0).value(QStringLiteral("achievementsUnlocked")).toInt(), 1);
  QCOMPARE(games.get(0).value(QStringLiteral("achievementsTotal")).toInt(), 2);

  AchievementModel achievements(database, &settings);
  achievements.load(QStringLiteral("10"));
  QCOMPARE(achievements.unlocked(), 1);
  QCOMPARE(achievements.total(), 2);
  QCOMPARE(achievements.rowCount(), 2);
  QCOMPARE(achievements.data(achievements.index(0), AchievementModel::TitleRole).toString(),
           QStringLiteral("First Win"));

  const QString updateConnection = QStringLiteral("achievement-sort-update");
  {
    QSqlDatabase update = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), updateConnection);
    update.setDatabaseName(database);
    QVERIFY(update.open());
    QSqlQuery query(update);
    QVERIFY(query.exec(QStringLiteral(
        "UPDATE achievements SET unlocked = 1, unlock_time = 1600000000 "
        "WHERE app_id = '10' AND api_name = 'WIN_TWO'")));
    update.close();
  }
  QSqlDatabase::removeDatabase(updateConnection);

  achievements.load(QStringLiteral("10"));
  QCOMPARE(achievements.data(achievements.index(0), AchievementModel::TitleRole).toString(),
           QStringLiteral("Second Win"));
  achievements.setSortMode(1);
  QCOMPARE(achievements.data(achievements.index(0), AchievementModel::TitleRole).toString(),
           QStringLiteral("First Win"));
  {
    QSqlDatabase update = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), updateConnection);
    update.setDatabaseName(database);
    QVERIFY(update.open());
    QSqlQuery query(update);
    QVERIFY(query.exec(QStringLiteral(
        "UPDATE achievement_summary SET unlocked = 0, total = 0, source = "
        "'retroachievements' WHERE app_id = '10'")));
    QVERIFY(query.exec(QStringLiteral("DELETE FROM achievements WHERE app_id = '10'")));
    update.close();
  }
  QSqlDatabase::removeDatabase(updateConnection);
  achievements.load(QStringLiteral("10"));
  QCOMPARE(achievements.total(), 0);
  QCOMPARE(achievements.statusText(), QStringLiteral("This game has no RetroAchievements."));

  QVERIFY(AchievementModel::acceptsIconUrl(QUrl(QStringLiteral(
      "https://steamcdn-a.akamaihd.net/steamcommunity/public/images/apps/10/icon.jpg"))));
  QVERIFY(AchievementModel::acceptsIconUrl(
      QUrl(QStringLiteral("https://shared.steamstatic.com/icon.jpg"))));
  QVERIFY(!AchievementModel::acceptsIconUrl(
      QUrl(QStringLiteral("https://steamcdn-a.akamaihd.net.example.com/icon.jpg"))));
  QVERIFY(!AchievementModel::acceptsIconUrl(
      QUrl(QStringLiteral("http://steamcdn-a.akamaihd.net/icon.jpg"))));
  QVERIFY(AchievementModel::acceptsIconUrl(
      QUrl(QStringLiteral("https://media.retroachievements.org/Badge/012345.png"))));
  QVERIFY(!AchievementModel::acceptsIconUrl(
      QUrl(QStringLiteral("https://media.retroachievements.org.example.com/Badge/x.png"))));
  // Steam's schema names the old CDN, which has no icons for recent games.
  QCOMPARE(AchievementModel::downloadUrl(QUrl(QStringLiteral(
               "https://steamcdn-a.akamaihd.net/steamcommunity/public/images/apps/4115450/"
               "1dbb0e112a7bd93e1bb156336cf4d09f4c89a2e4.jpg"))),
           QUrl(QStringLiteral("https://shared.fastly.steamstatic.com/community_assets/images/"
                               "apps/4115450/1dbb0e112a7bd93e1bb156336cf4d09f4c89a2e4.jpg")));
  QCOMPARE(AchievementModel::downloadUrl(QUrl(QStringLiteral(
               "https://cdn.akamai.steamstatic.com/steamcommunity/public/images/apps/10/a.jpg"))),
           QUrl(QStringLiteral(
               "https://shared.fastly.steamstatic.com/community_assets/images/apps/10/a.jpg")));
  const QUrl shared(
      QStringLiteral("https://shared.steamstatic.com/community_assets/images/apps/10/a.jpg"));
  QCOMPARE(AchievementModel::downloadUrl(shared), shared);
  const QUrl badge(QStringLiteral("https://media.retroachievements.org/Badge/012345.png"));
  QCOMPARE(AchievementModel::downloadUrl(badge), badge);

  // Xbox art is a 16:9 picture: a framed icon on a backdrop that darkens toward the corners.
  QImage art(480, 270, QImage::Format_RGB32);
  for (int y = 0; y < art.height(); ++y) {
    for (int x = 0; x < art.width(); ++x) {
      const int shade = 58 - (std::abs(x - 240) + std::abs(y - 135)) / 12;
      art.setPixel(x, y, qRgb(shade, shade, shade - 2));
    }
  }
  art.setPixel(20, 20, qRgb(255, 255, 255));
  for (int y = 63; y < 207; ++y) {
    for (int x = 168; x < 312; ++x) {
      const bool frame = x < 172 || x >= 308 || y < 67 || y >= 203;
      art.setPixel(x, y, frame ? qRgb(230, 230, 230) : qRgb(10, 10, 10));
    }
  }
  const QImage icon = AchievementModel::squareIcon(art);
  QCOMPARE(icon.size(), QSize(144, 144));
  QCOMPARE(icon.pixel(0, 0), qRgb(230, 230, 230));
  QCOMPARE(icon.pixel(72, 72), qRgb(10, 10, 10));
  // A picture that fills the frame keeps its middle.
  QImage scene(480, 270, QImage::Format_RGB32);
  for (int y = 0; y < scene.height(); ++y) {
    for (int x = 0; x < scene.width(); ++x) {
      scene.setPixel(x, y, (x / 8 + y / 8) % 2 ? qRgb(200, 40, 40) : qRgb(30, 30, 200));
    }
  }
  QCOMPARE(AchievementModel::squareIcon(scene), scene.copy(105, 0, 270, 270));
  // Square art, such as Steam's and RetroAchievements', is left alone.
  QImage square(64, 64, QImage::Format_RGB32);
  square.fill(qRgb(1, 2, 3));
  QCOMPARE(AchievementModel::squareIcon(square), square);
}

void CoreTests::steamAchievementApiParsesPlayerSchemaAndRarity() {
  const QByteArray player =
      R"({"playerstats":{"success":true,"achievements":[{"apiname":"FIRST","achieved":1,"unlocktime":1700000000},{"apiname":"HIDDEN","achieved":0,"unlocktime":0}]}})";
  const QByteArray schema =
      R"({"game":{"availableGameStats":{"achievements":[{"name":"FIRST","displayName":"First Step","description":"Begin","icon":"https://shared.steamstatic.com/first.jpg","hidden":0},{"name":"HIDDEN","displayName":"Secret","description":"","icon":"https://shared.steamstatic.com/hidden.jpg","hidden":1}]}}})";
  const QByteArray rarity =
      R"({"achievementpercentages":{"achievements":[{"name":"FIRST","percent":42.5},{"name":"HIDDEN","percent":3.25}]}})";

  SteamAchievementApiResult result;
  QString error;
  QCOMPARE(SteamAchievementApi::parse(player, schema, rarity, &result, &error),
           SteamApiState::Ready);
  QVERIFY(error.isEmpty());
  QCOMPARE(result.unlocked, 1);
  QCOMPARE(result.total, 2);
  QCOMPARE(result.achievements.at(0).title, QStringLiteral("First Step"));
  QCOMPARE(result.achievements.at(0).rarity, 42.5);
  QVERIFY(result.achievements.at(1).hidden);
}

void CoreTests::steamAchievementApiClassifiesFailures() {
  QCOMPARE(SteamAchievementApi::authenticatedHost(), QStringLiteral("api.steampowered.com"));
  QCOMPARE(SteamAchievementApi::classifyHttpResponse(0, true), SteamApiState::Offline);
  QCOMPARE(SteamAchievementApi::classifyHttpResponse(403, false), SteamApiState::InvalidKey);
  QCOMPARE(SteamAchievementApi::classifyHttpResponse(429, false), SteamApiState::RateLimited);
  QCOMPARE(SteamAchievementApi::classifyHttpResponse(429, true), SteamApiState::RateLimited);
  QCOMPARE(SteamAchievementApi::classifyHttpResponse(500, true), SteamApiState::RemoteError);

  SteamAchievementApiResult result;
  QString error;
  const QByteArray privatePlayer =
      R"({"playerstats":{"success":false,"error":"Profile is private"}})";
  QCOMPARE(SteamAchievementApi::parse(privatePlayer, R"({"game":{}})", R"({})", &result, &error),
           SteamApiState::PrivateProfile);
  QVERIFY(!error.isEmpty());
  const QByteArray invalidKey = R"({"playerstats":{"success":false,"error":"Invalid API key"}})";
  QCOMPARE(SteamAchievementApi::parse(invalidKey, R"({"game":{}})", R"({})", &result, &error),
           SteamApiState::InvalidKey);
  QCOMPARE(SteamAchievementApi::parse("not json", R"({"game":{}})", R"({})", &result, &error),
           SteamApiState::RemoteError);
  QVERIFY(SteamAchievementApi::isNoStatsResponse(
      R"({"playerstats":{"error":"Requested app has no stats","success":false}})"));
  QVERIFY(!SteamAchievementApi::isNoStatsResponse(privatePlayer));
  // Steam answers HTTP 403 with this body when game details are private; the key is valid.
  const QByteArray notPublic =
      R"({"playerstats":{"error":"Profile is not public","success":false}})";
  QVERIFY(SteamAchievementApi::isPrivateProfileResponse(notPublic));
  QVERIFY(SteamAchievementApi::isPrivateProfileResponse(privatePlayer));
  QVERIFY(!SteamAchievementApi::isPrivateProfileResponse(invalidKey));
  QVERIFY(!SteamAchievementApi::isPrivateProfileResponse("not json"));
  QCOMPARE(SteamAchievementApi::parse(notPublic, R"({"game":{}})", R"({})", &result, &error),
           SteamApiState::PrivateProfile);
  QVERIFY(!SteamAchievementApi::isNoStatsResponse("not json"));
  QVERIFY(!SteamAchievementApi::isNoStatsResponse(R"({"playerstats":{"success":true}})"));
}

void CoreTests::steamOwnedGamesApiParsesLibraryAndPrivacy() {
  QVector<SteamOwnedGameRecord> games;
  QString error;
  QCOMPARE(
      SteamOwnedGamesApi::parse(
          R"({"response":{"game_count":2,"games":[{"appid":10,"name":"Counter-Strike","playtime_forever":125},{"appid":30,"name":"Portal","playtime_forever":60}]}})",
          &games, &error),
      SteamApiState::Ready);
  QVERIFY(error.isEmpty());
  QCOMPARE(games.size(), 2);
  QCOMPARE(games.at(0).appId, QStringLiteral("10"));
  QCOMPARE(games.at(0).title, QStringLiteral("Counter-Strike"));
  QCOMPARE(games.at(0).playtimeMinutes, 125);

  QCOMPARE(SteamOwnedGamesApi::parse(R"({"response":{}})", &games, &error),
           SteamApiState::PrivateProfile);
  QVERIFY(!error.isEmpty());
  QCOMPARE(SteamOwnedGamesApi::parse(R"({"response":{"game_count":0}})", &games, &error),
           SteamApiState::Ready);
  QVERIFY(games.isEmpty());
  QCOMPARE(SteamOwnedGamesApi::parse(R"({"response":{"game_count":2}})", &games, &error),
           SteamApiState::RemoteError);
  // Steam's game_count is not reliable for large accounts; the array is the truth.
  QCOMPARE(SteamOwnedGamesApi::parse(
               R"({"response":{"game_count":2,"games":[{"appid":10,"name":"Counter-Strike"}]}})",
               &games, &error),
           SteamApiState::Ready);
  QCOMPARE(games.size(), 1);
  // Duplicates, nameless entries, and Steam tools are skipped instead of failing the sync.
  QCOMPARE(
      SteamOwnedGamesApi::parse(
          R"({"response":{"game_count":5,"games":[{"appid":10,"name":"Counter-Strike"},{"appid":10,"name":"Duplicate"},{"appid":11,"name":""},{"appid":1493710,"name":"Proton Experimental"},{"appid":1628350,"name":"Steam Linux Runtime 3.0 sniper"},{"appid":30,"name":"Portal"}]}})",
          &games, &error),
      SteamApiState::Ready);
  QCOMPARE(games.size(), 2);
  QCOMPARE(games.at(1).appId, QStringLiteral("30"));
  QCOMPARE(SteamOwnedGamesApi::parse("not json", &games, &error), SteamApiState::RemoteError);
  QVERIFY(SteamOwnedGamesApi::messageForState(SteamApiState::Offline)
              .contains(QStringLiteral("owned games")));
  QVERIFY(SteamOwnedGamesApi::messageForState(SteamApiState::RemoteError)
              .contains(QStringLiteral("owned games")));
  QVERIFY(!SteamOwnedGamesApi::messageForState(SteamApiState::Offline)
               .contains(QStringLiteral("achievement")));
}

void CoreTests::steamOwnedGamesRemainOptionalAndFilterByInstallation() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  settings.setSteamId(QStringLiteral("76561198000000000"));
  settings.setSteamId(QStringLiteral("12345678"));
  settings.setSteamId(QStringLiteral("tsouth89"));
  QCOMPARE(settings.steamId(), QStringLiteral("76561198000000000"));
  {
    SteamGameModel schema(database, &settings);
  }

  const QString connection = QStringLiteral("owned-games-fixture");
  {
    QSqlDatabase setup = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    setup.setDatabaseName(database);
    QVERIFY(setup.open());
    QSqlQuery query(setup);
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO games(app_id, title) VALUES('10', 'Counter-Strike'), ('30', 'Portal'), "
        "('40', 'Other Account Game')")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO owned_games(steam_id, app_id, playtime_minutes, synced_at) VALUES"
        "('76561198000000000', '10', 125, 1700000000), "
        "('76561198000000000', '30', 60, 1700000000), "
        "('76561198000000001', '40', 30, 1700000000)")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO installations(app_id, install_dir, library_path, manifest_path, cover_path, "
        "hero_path, logo_path, last_played, playtime_minutes, observed_at) VALUES"
        "('10', 'Counter-Strike', '/games', '/manifests/10', '', '', '', 0, 100, 1700000000)")));
    setup.close();
  }
  QSqlDatabase::removeDatabase(connection);

  SteamGameModel games(database, &settings);
  QCOMPARE(games.rowCount(), 2);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QCOMPARE(library.rowCount(), 1);
  QVERIFY(library.get(0).value(QStringLiteral("installed")).toBool());

  library.setAvailability(LibraryFilterModel::Availability::AllGames);
  QCOMPARE(library.rowCount(), 2);
  library.setAvailability(LibraryFilterModel::Availability::ReadyToInstall);
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(library.get(0).value(QStringLiteral("appId")).toString(), QStringLiteral("30"));
  QVERIFY(!library.get(0).value(QStringLiteral("installed")).toBool());

  settings.setSteamId(QStringLiteral("76561198000000001"));
  library.setAvailability(LibraryFilterModel::Availability::AllGames);
  QCOMPARE(library.rowCount(), 2);
  library.setAvailability(LibraryFilterModel::Availability::ReadyToInstall);
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(library.get(0).value(QStringLiteral("appId")).toString(), QStringLiteral("40"));
}

void CoreTests::steamOwnedLibraryHandlesTwoThousandGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  AppSettings settings(directory.path() + QStringLiteral("/config.toml"));
  const QString steamId = QStringLiteral("76561198000000000");
  settings.setSteamId(steamId);
  {
    SteamGameModel schema(database, &settings);
  }

  const QString connection = QStringLiteral("large-owned-games-fixture");
  {
    QSqlDatabase setup = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    setup.setDatabaseName(database);
    QVERIFY(setup.open());
    QVERIFY(setup.transaction());
    QSqlQuery gameQuery(setup);
    gameQuery.prepare(QStringLiteral("INSERT INTO games(app_id, title) VALUES(?, ?)"));
    QSqlQuery ownedQuery(setup);
    ownedQuery.prepare(
        QStringLiteral("INSERT INTO owned_games(steam_id, app_id, playtime_minutes, synced_at) "
                       "VALUES(?, ?, ?, 1700000000)"));
    for (int index = 1; index <= 2000; ++index) {
      const QString appId = QString::number(index);
      gameQuery.bindValue(0, appId);
      gameQuery.bindValue(1, QStringLiteral("Owned Game %1").arg(index));
      QVERIFY(gameQuery.exec());
      ownedQuery.bindValue(0, steamId);
      ownedQuery.bindValue(1, appId);
      ownedQuery.bindValue(2, index);
      QVERIFY(ownedQuery.exec());
    }
    QVERIFY(setup.commit());
    setup.close();
  }
  QSqlDatabase::removeDatabase(connection);

  SteamGameModel games(database, &settings);
  QCOMPARE(games.rowCount(), 2000);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QCOMPARE(library.rowCount(), 0);
  library.setAvailability(LibraryFilterModel::Availability::AllGames);
  QCOMPARE(library.rowCount(), 2000);
  library.setAvailability(LibraryFilterModel::Availability::ReadyToInstall);
  QCOMPARE(library.rowCount(), 2000);
}

void CoreTests::steamLauncherBuildsSafeUrls() {
  QCOMPARE(SteamLauncher::launchUrl(QStringLiteral("440")),
           QUrl(QStringLiteral("steam://rungameid/440")));
  QCOMPARE(SteamLauncher::manageUrl(QStringLiteral("440")),
           QUrl(QStringLiteral("steam://nav/games/details/440")));
  QCOMPARE(SteamLauncher::installUrl(QStringLiteral("440")),
           QUrl(QStringLiteral("steam://install/440")));
  QCOMPARE(SteamLauncher::launchUrl(QStringLiteral("3236138358")),
           QUrl(QStringLiteral("steam://rungameid/13899108412974694400")));
  QCOMPARE(SteamLauncher::launchUrl(QStringLiteral("13899108412974694400")),
           QUrl(QStringLiteral("steam://rungameid/13899108412974694400")));
  QVERIFY(SteamLauncher::launchUrl(QStringLiteral("440;touch /tmp/nope")).isEmpty());
  QVERIFY(SteamLauncher::installUrl(QStringLiteral("440;touch /tmp/nope")).isEmpty());

  // Launches go to the Steam client itself, not the desktop URL handler: some Steam
  // packages register no steam:// handler and xdg-open would fall back to a browser.
  // Native Steam is tried first, then Flatpak Steam, so a stale native binary still
  // reaches an installed Flatpak client.
  const QUrl launch = SteamLauncher::launchUrl(QStringLiteral("440"));
  const QList<LaunchCommand> both =
      SteamLauncher::steamCommands(launch, QStringLiteral("/usr/bin/steam"), true);
  QCOMPARE(both.size(), 2);
  QCOMPARE(both.at(0).program, QStringLiteral("/usr/bin/steam"));
  QCOMPARE(both.at(0).arguments, QStringList{QStringLiteral("steam://rungameid/440")});
  QCOMPARE(both.at(1).program, QStringLiteral("flatpak"));
  QCOMPARE(both.at(1).arguments,
           (QStringList{QStringLiteral("run"), QStringLiteral("com.valvesoftware.Steam"),
                        QStringLiteral("steam://rungameid/440")}));
  const QList<LaunchCommand> nativeOnly =
      SteamLauncher::steamCommands(launch, QStringLiteral("/usr/bin/steam"), false);
  QCOMPARE(nativeOnly.size(), 1);
  QCOMPARE(nativeOnly.at(0).program, QStringLiteral("/usr/bin/steam"));
  const QList<LaunchCommand> flatpakOnly = SteamLauncher::steamCommands(launch, QString{}, true);
  QCOMPARE(flatpakOnly.size(), 1);
  QCOMPARE(flatpakOnly.at(0).program, QStringLiteral("flatpak"));
  QVERIFY(SteamLauncher::steamCommands(launch, QString{}, false).isEmpty());
  QVERIFY(SteamLauncher::steamCommands(QUrl(QStringLiteral("https://example.com")),
                                       QStringLiteral("/usr/bin/steam"), true)
              .isEmpty());
  QVERIFY(SteamLauncher::steamCommands(QUrl{}, QStringLiteral("/usr/bin/steam"), true).isEmpty());
}

void CoreTests::steamStartsInTheBackground() {
  const QList<LaunchCommand> both =
      SteamLauncher::backgroundCommands(QStringLiteral("/usr/bin/steam"), true);
  QCOMPARE(both.size(), 2);
  QCOMPARE(both.at(0).program, QStringLiteral("/usr/bin/steam"));
  QCOMPARE(both.at(0).arguments, QStringList{QStringLiteral("-silent")});
  QCOMPARE(both.at(1).program, QStringLiteral("flatpak"));
  QCOMPARE(both.at(1).arguments,
           (QStringList{QStringLiteral("run"), QStringLiteral("com.valvesoftware.Steam"),
                        QStringLiteral("-silent")}));
  QVERIFY(SteamLauncher::backgroundCommands(QString{}, false).isEmpty());

  // A running client, or its launcher script, is found by process name only.
  QTemporaryDir proc;
  QVERIFY(proc.isValid());
  writeFile(proc.filePath(QStringLiteral("100/comm")), "bash\n");
  writeFile(proc.filePath(QStringLiteral("101/comm")), "steamwebhelper\n");
  writeFile(proc.filePath(QStringLiteral("self/comm")), "steam\n");
  QVERIFY(!SteamLauncher::clientRunning(proc.path()));
  writeFile(proc.filePath(QStringLiteral("102/comm")), "steam\n");
  QVERIFY(SteamLauncher::clientRunning(proc.path()));
}

void CoreTests::lutrisScannerImportsOnlyLaunchableGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataRoot = directory.path() + QStringLiteral("/lutris");
  createLutrisFixture(dataRoot);

  const LutrisScanResult result = LutrisScanner::scan({dataRoot + QStringLiteral("/pga.db")});
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 1);
  QCOMPARE(result.games.constFirst().id, QStringLiteral("7"));
  QCOMPARE(result.games.constFirst().title, QStringLiteral("Signal Hill"));
  QCOMPARE(result.games.constFirst().playtimeMinutes, 150);
  QVERIFY(result.games.constFirst().coverPath.endsWith(QStringLiteral("signal-hill.jpg")));
}

void CoreTests::lutrisModelIsRepeatableAndPreservesLocalState() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataRoot = directory.path() + QStringLiteral("/lutris");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createLutrisFixture(dataRoot);

  LutrisGameModel model(database);
  const QString source = dataRoot + QStringLiteral("/pga.db");
  model.refreshFromDatabases({source});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.detectedPaths(), QStringList({source}));
  QVERIFY(model.lastScan() > 0);
  model.toggleFavorite(0);
  model.toggleHidden(0);
  model.refreshFromDatabases({source});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.data(model.index(0), GameRoles::Favorite).toBool());
  QVERIFY(model.data(model.index(0), GameRoles::Hidden).toBool());
  LutrisGameModel reloaded(database);
  QCOMPARE(reloaded.detectedPaths(), QStringList({source}));
  QCOMPARE(reloaded.lastScan(), model.lastScan());
}

void CoreTests::malformedLutrisDataDoesNotReplaceCachedGames() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataRoot = directory.path() + QStringLiteral("/lutris");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createLutrisFixture(dataRoot);
  LutrisGameModel model(database);
  model.refreshFromDatabases({dataRoot + QStringLiteral("/pga.db")});
  QCOMPARE(model.rowCount(), 1);

  const QString malformed = directory.path() + QStringLiteral("/malformed.db");
  writeFile(malformed, "not sqlite");
  model.refreshFromDatabases({malformed});
  QCOMPARE(model.rowCount(), 1);
  QVERIFY(model.statusText().startsWith(QStringLiteral("Lutris scan interrupted")));
}

void CoreTests::unifiedLibraryFiltersSourcesAndRoutesFavorites() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataRoot = directory.path() + QStringLiteral("/lutris");
  createLutrisFixture(dataRoot);
  MockGameModel demo(nullptr, 2);
  LutrisGameModel lutris(directory.path() + QStringLiteral("/omakade.sqlite3"));
  lutris.refreshFromDatabases({dataRoot + QStringLiteral("/pga.db")});
  UnifiedGameModel games;
  games.addSourceModel(&demo);
  games.addSourceModel(&lutris);
  LibraryFilterModel library;
  library.setSourceModel(&games);

  QCOMPARE(library.rowCount(), 3);
  library.setSourceFilter(QStringLiteral("Lutris"));
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(library.get(0).value(QStringLiteral("title")).toString(), QStringLiteral("Signal Hill"));
  library.toggleFavorite(0);
  QVERIFY(lutris.data(lutris.index(0), GameRoles::Favorite).toBool());
}

void CoreTests::unifiedLibraryCanDisableSourcesAtRuntime() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataRoot = directory.path() + QStringLiteral("/lutris");
  createLutrisFixture(dataRoot);
  MockGameModel demo(nullptr, 2);
  LutrisGameModel lutris(directory.path() + QStringLiteral("/omakade.sqlite3"));
  lutris.refreshFromDatabases({dataRoot + QStringLiteral("/pga.db")});
  UnifiedGameModel games;
  games.addSourceModel(&demo);
  games.addSourceModel(&lutris);
  QCOMPARE(games.rowCount(), 3);
  games.setSourceEnabled(QStringLiteral("Lutris"), false);
  QCOMPARE(games.rowCount(), 2);
  games.setSourceEnabled(QStringLiteral("Lutris"), true);
  QCOMPARE(games.rowCount(), 3);
}

void CoreTests::artworkSlotsMigratePersistAndResetIndependently() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/library.sqlite3");
  const QString source = directory.path() + QStringLiteral("/transparent logo.png");
  QImage image(180, 90, QImage::Format_ARGB32);
  image.fill(Qt::transparent);
  image.setPixelColor(10, 10, Qt::white);
  QVERIFY(image.save(source));
  const QString legacy = directory.path() + QStringLiteral("/legacy.png");
  QVERIFY(image.save(legacy));
  // Migrate the exact pre-feature artwork table without discarding its cover.
  const QString fixtureConnection = QStringLiteral("legacy-artwork");
  {
    QSqlDatabase fixture = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), fixtureConnection);
    fixture.setDatabaseName(database);
    QVERIFY(fixture.open());
    QSqlQuery query(fixture);
    QVERIFY(query.exec(QStringLiteral("CREATE TABLE artwork_overrides (source TEXT NOT NULL, runner TEXT NOT NULL, "
                                     "app_id TEXT NOT NULL, cover_path TEXT NOT NULL, PRIMARY KEY(source, runner, app_id))")));
    query.prepare(QStringLiteral("INSERT INTO artwork_overrides VALUES('Demo', '', 'demo-0', ?)"));
    query.addBindValue(legacy);
    QVERIFY(query.exec());
  }
  QSqlDatabase::removeDatabase(fixtureConnection);
  QString heroPath, logoPath;
  {
    MockGameModel demo(nullptr, 2);
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
    LibraryFilterModel library;
    library.setSourceModel(&games);
    QCOMPARE(library.get(0).value(QStringLiteral("coverPath")).toString(), QUrl::fromLocalFile(legacy).toString());
    QVERIFY(library.setCustomArtwork(0, QStringLiteral("hero"), QUrl::fromLocalFile(source)));
    QVERIFY(library.setCustomArtwork(0, QStringLiteral("logo"), QUrl::fromLocalFile(source)));
    heroPath = QUrl(library.get(0).value(QStringLiteral("heroPath")).toString()).toLocalFile();
    logoPath = QUrl(library.get(0).value(QStringLiteral("logoPath")).toString()).toLocalFile();
    QVERIFY(heroPath != logoPath);
    QVERIFY(QImage(logoPath).pixelColor(0, 0).alpha() == 0);
    QVERIFY(!library.setCustomArtwork(0, QStringLiteral("invalid"), QUrl::fromLocalFile(source)));
    writeFile(directory.path() + QStringLiteral("/invalid.png"), "not an image");
    QVERIFY(!library.setCustomArtwork(0, QStringLiteral("logo"),
                                     QUrl::fromLocalFile(directory.path() + QStringLiteral("/invalid.png"))));
    QCOMPARE(QUrl(library.get(0).value(QStringLiteral("logoPath")).toString()).toLocalFile(), logoPath);
    QVERIFY(library.get(0).value(QStringLiteral("customCover")).toBool());
    QVERIFY(library.get(0).value(QStringLiteral("customHero")).toBool());
    QVERIFY(library.get(0).value(QStringLiteral("customLogo")).toBool());
    const QVariantMap second = library.installations(1).first().toMap();
    QVERIFY(library.linkGames(0, second.value(QStringLiteral("source")).toString(),
                              second.value(QStringLiteral("runner")).toString(),
                              second.value(QStringLiteral("appId")).toString()));
    QVERIFY(library.get(0).value(QStringLiteral("customLogo")).toBool());
    QVERIFY(library.unlinkGames(0));
    QVERIFY(QFile::remove(source));
  }
  MockGameModel demo(nullptr, 2);
  UnifiedGameModel games(database);
  games.addSourceModel(&demo);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QVERIFY(library.get(0).value(QStringLiteral("customLogo")).toBool());
  QVERIFY(library.resetCustomArtwork(0, QStringLiteral("hero")));
  QVERIFY(!QFileInfo::exists(heroPath));
  QVERIFY(QFileInfo::exists(logoPath));
  QVERIFY(QFileInfo::exists(legacy));
  QVERIFY(library.get(0).value(QStringLiteral("customCover")).toBool());
  QVERIFY(library.get(0).value(QStringLiteral("customLogo")).toBool());
  QVERIFY(!library.get(0).value(QStringLiteral("customHero")).toBool());
  QCOMPARE(library.get(0).value(QStringLiteral("heroPath")), demo.data(demo.index(0), GameRoles::HeroPath));
  QVERIFY(library.resetCustomArtwork(0, QStringLiteral("logo")));
  QVERIFY(library.resetCustomCover(0));
  // A migrated external path is not owned by Omakade and must never be deleted.
  QVERIFY(QFileInfo::exists(legacy));
}

void CoreTests::pauseUnfocusedSettingRoundTripsAndDefaultsOff() {
  QTemporaryDir temp;
  const QString path = temp.filePath("config.toml");
  {
    AppSettings settings(path);
    // Off unless asked for: a game left running on purpose must keep counting.
    QVERIFY(!settings.pauseUnfocusedSessions());
    QVERIFY(!settings.backupSettings().contains("pause_unfocused_sessions") ||
            !settings.backupSettings().value("pause_unfocused_sessions").toBool());
    settings.setPauseUnfocusedSessions(true);
    QVERIFY(settings.pauseUnfocusedSessions());
  }
  // The key the daemon reads must be the one the app writes.
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
  const QString contents = QString::fromUtf8(file.readAll());
  QVERIFY2(contents.contains("pause_unfocused_sessions = true"), qPrintable(contents));
  file.close();
  {
    AppSettings reopened(path);
    QVERIFY(reopened.pauseUnfocusedSessions());
  }
  // An explicit false is honored, not confused with an absent key.
  {
    AppSettings settings(path);
    settings.setPauseUnfocusedSessions(false);
  }
  {
    AppSettings reopened(path);
    QVERIFY(!reopened.pauseUnfocusedSessions());
  }
}

void CoreTests::discordPresenceSettingRoundTripsAndDefaultsOff() {
  QTemporaryDir temp;
  const QString path = temp.filePath("config.toml");
  {
    AppSettings settings(path);
    // Off unless asked for: nobody's Discord status changes without opting in.
    QVERIFY(!settings.discordPresence());
    QVERIFY(!settings.backupSettings().contains("discord_presence") ||
            !settings.backupSettings().value("discord_presence").toBool());
    QVERIFY(settings.discordClientId().isEmpty());
    settings.setDiscordPresence(true);
    settings.setDiscordClientId("123456789012345678");
    QVERIFY(settings.discordPresence());
  }
  // Both keys the daemon reads must be the ones the app writes.
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
  const QString contents = QString::fromUtf8(file.readAll());
  QVERIFY2(contents.contains("discord_presence = true"), qPrintable(contents));
  QVERIFY2(contents.contains("discord_client_id = \"123456789012345678\""), qPrintable(contents));
  file.close();
  {
    AppSettings reopened(path);
    QVERIFY(reopened.discordPresence());
    QCOMPARE(reopened.discordClientId(), QStringLiteral("123456789012345678"));
    // A settings save rebuilds the whole file, so an id the user wrote by hand must
    // survive one. Saving an unrelated setting is the case that would lose it.
    reopened.setReducedMotion(!reopened.reducedMotion());
  }
  {
    AppSettings reopened(path);
    QCOMPARE(reopened.discordClientId(), QStringLiteral("123456789012345678"));
    QVERIFY(reopened.discordPresence());
  }
  // A malformed id is dropped rather than handed to the socket, and an explicit
  // false is honored rather than confused with an absent key.
  {
    QFile handwritten(path);
    QVERIFY(handwritten.open(QIODevice::WriteOnly | QIODevice::Text));
    handwritten.write("discord_presence = false\ndiscord_client_id = \"not-a-snowflake\"\n");
    handwritten.close();
  }
  {
    AppSettings reopened(path);
    QVERIFY(reopened.discordClientId().isEmpty());
    QVERIFY(!reopened.discordPresence());
  }
}

void CoreTests::backupSettingsApplyAtomicallyAndKeepAccounts() {
  QTemporaryDir temp;
  const QString path = temp.filePath("settings.toml");
  AppSettings settings(path);
  settings.setSteamId("76561198000000000");
  settings.setIgdbClientId("localclient");
  settings.setRetroAchievementsUsername("local-user");
  QCOMPARE(settings.igdbClientId(), QString("localclient"));
  settings.setSunshineGameApps(true);
  settings.setCouchModeEnabled(true);
  QVERIFY(settings.applyBackupSettings({{"reduced_motion", true}, {"gog_library_paths", QJsonArray{"/offline/GOG"}},
                                        {"library_sort_mode", "installed"}}, false));
  QVERIFY(settings.reducedMotion()); QVERIFY(settings.couchModeEnabled());
  QCOMPARE(settings.gogLibraryPaths(), QStringList{"/offline/GOG"});
  QCOMPARE(settings.librarySortMode(), 5);
  QVERIFY(!settings.applyBackupSettings({{"library_sort_mode", "random"}}, false));
  QCOMPARE(settings.librarySortMode(), 5);
  QVERIFY(settings.applyBackupSettings({{"reduced_motion", true}}, true));
  QVERIFY(settings.reducedMotion()); QVERIFY(!settings.couchModeEnabled());
  QVERIFY(settings.gogLibraryPaths().isEmpty());
  QCOMPARE(settings.librarySortMode(), 0);
  QCOMPARE(settings.steamId(), QString("76561198000000000"));
  QCOMPARE(settings.igdbClientId(), QString("localclient"));
  QCOMPARE(settings.retroAchievementsUsername(), QString("local-user"));
  QVERIFY(settings.sunshineGameApps());
  AppSettings reopened(path);
  QCOMPARE(reopened.backupSettings(), settings.backupSettings());
  QCOMPARE(reopened.steamId(), settings.steamId());
  const auto before = settings.backupSettings();
  QVERIFY(!settings.applyBackupSettings({{"steam_id", "not-allowed"}}, false));
  QCOMPARE(settings.backupSettings(), before);
  const QString unavailable = temp.filePath("unavailable");
  writeFile(unavailable, "a regular file blocks the parent directory");
  AppSettings blocked(unavailable + "/settings.toml");
  const auto unchanged = blocked.backupSettings();
  QVERIFY(!blocked.applyBackupSettings({{"reduced_motion", true}}, false));
  QCOMPARE(blocked.backupSettings(), unchanged);
}

void CoreTests::backupDatabaseMergeReplaceAndRollback() {
  QTemporaryDir sourceRoot, targetRoot;
  const QString sourcePath = sourceRoot.filePath("library.sqlite");
  const QString targetPath = targetRoot.filePath("library.sqlite");
  const QString executable = sourceRoot.filePath("native.sh");
  writeFile(executable, "#!/bin/sh\nexit 0\n");
  QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  QString manualId, archivedFilter;
  {
    ManualGameModel manual(sourcePath);
    manualId = manual.saveEntry({{"title", "Portable manual"}, {"executable", executable},
        {"directory", sourceRoot.path()}, {"arguments", QStringList{"", "literal argument"}}});
    QVERIFY(!manualId.isEmpty());
    MockGameModel source(nullptr, 4);
    UnifiedGameModel model(sourcePath); model.addSourceModel(&source); model.addSourceModel(&manual);
    LibraryFilterModel filter; filter.setSourceModel(&model);
    QVERIFY(filter.linkGames(filter.indexOf("Demo", "", "demo-0"), "Demo", "", "demo-1"));
    const int row = filter.indexOf("Demo", "", "demo-0");
    QVERIFY(filter.setPreferredInstallation(row, "Demo", "", "demo-1"));
    filter.toggleSelection(row);
    QVERIFY(filter.applyBulkChanges({{"favorite", true}, {"status", "completed"},
        {"tagsAdd", "portable"}, {"collection", "Weekend"}, {"collectionIncluded", true}}));
    QImage image(32, 64, QImage::Format_ARGB32); image.fill(QColor(10, 50, 90, 100));
    const QString cover = sourceRoot.filePath("cover.png"); QVERIFY(image.save(cover));
    QVERIFY(filter.setCustomArtwork(row, "cover", QUrl::fromLocalFile(cover)));
    archivedFilter = filter.saveCurrentFilter("Weekend"); QVERIFY(!archivedFilter.isEmpty());
  }
  BackupPayload incoming; QString error;
  QVERIFY2(BackupSnapshot::capture(sourcePath, {}, &incoming, &error), qPrintable(error));
  QVERIFY(QFile::remove(executable));
  {
    MockGameModel source(nullptr, 4);
    UnifiedGameModel model(targetPath); model.addSourceModel(&source);
    LibraryFilterModel filter; filter.setSourceModel(&model);
    QVERIFY(filter.linkGames(filter.indexOf("Demo", "", "demo-1"), "Demo", "", "demo-2"));
    QVERIFY(filter.linkGames(filter.indexOf("Demo", "", "demo-1"), "Demo", "", "demo-3"));
    QVERIFY(filter.setPreferredInstallation(filter.indexOf("Demo", "", "demo-1"), "Demo", "", "demo-2"));
    QVERIFY(!filter.saveCurrentFilter("Weekend").isEmpty());
    QVERIFY(filter.createCollection("Local only"));
  }
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", "restore-fixture"); database.setDatabaseName(targetPath); QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec("CREATE TABLE games(app_id TEXT PRIMARY KEY, favorite INTEGER, hidden INTEGER, title TEXT)"));
    QVERIFY(query.exec("INSERT INTO games VALUES('target-only', 1, 1, 'cache stays')"));
  }
  QSqlDatabase::removeDatabase("restore-fixture");
  QVERIFY2(BackupDatabase::restore(targetPath, incoming, BackupDatabase::Mode::Merge, &error), qPrintable(error));
  BackupPayload merged;
  QVERIFY2(BackupSnapshot::capture(targetPath, {}, &merged, &error), qPrintable(error));
  QCOMPARE(merged.library.value("saved_filters").toArray().size(), 2);
  QCOMPARE(merged.library.value("game_link_members").toArray().size(), 4);
  QCOMPARE(merged.library.value("launch_preferences").toArray().size(), 2);
  QString restoredName;
  for (const auto& value : merged.library.value("saved_filters").toArray()) {
    const auto row = value.toObject();
    if (row.value("id").toString() == archivedFilter) restoredName = row.value("name").toString();
  }
  QVERIFY(restoredName.contains("restored"));
  QVERIFY(BackupDatabase::restore(targetPath, incoming, BackupDatabase::Mode::Merge, &error));
  BackupPayload replayed; QVERIFY(BackupSnapshot::capture(targetPath, {}, &replayed, &error));
  QCOMPARE(replayed.library, merged.library); // Replaying a committed import is idempotent.
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", "restore-failure"); database.setDatabaseName(targetPath); QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec("CREATE TRIGGER reject_restore BEFORE INSERT ON game_organization BEGIN SELECT RAISE(ABORT, 'injected restore failure'); END"));
  }
  QSqlDatabase::removeDatabase("restore-failure");
  QVERIFY(!BackupDatabase::restore(targetPath, incoming, BackupDatabase::Mode::Replace, &error));
  BackupPayload afterFailure; QVERIFY(BackupSnapshot::capture(targetPath, {}, &afterFailure, &error));
  QCOMPARE(afterFailure.library, merged.library);
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", "restore-failure"); database.setDatabaseName(targetPath); QVERIFY(database.open());
    QSqlQuery query(database); QVERIFY(query.exec("DROP TRIGGER reject_restore"));
  }
  QSqlDatabase::removeDatabase("restore-failure");
  QVERIFY2(BackupDatabase::restore(targetPath, incoming, BackupDatabase::Mode::Replace, &error), qPrintable(error));
  BackupPayload replaced; QVERIFY2(BackupSnapshot::capture(targetPath, {}, &replaced, &error), qPrintable(error));
  QCOMPARE(replaced.library.value("saved_filters").toArray().size(), 1);
  QCOMPARE(replaced.library.value("saved_filters").toArray().first().toObject().value("name").toString(), QString("Weekend"));
  QCOMPARE(replaced.library.value("game_link_members").toArray().size(), 2);
  QCOMPARE(replaced.library.value("collections").toArray().size(), 1);
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", "restore-check"); database.setDatabaseName(targetPath); QVERIFY(database.open());
    QSqlQuery query(database); QVERIFY(query.exec("SELECT favorite, hidden, title FROM games WHERE app_id='target-only'"));
    QVERIFY(query.next()); QCOMPARE(query.value(0).toInt(), 0); QCOMPARE(query.value(1).toInt(), 0); QCOMPARE(query.value(2).toString(), QString("cache stays"));
    query.finish();
    QVERIFY(query.exec("SELECT cover_path FROM artwork_overrides")); QVERIFY(query.next());
    QVERIFY(query.value(0).toString().startsWith(targetRoot.filePath("artwork/")));
    QVERIFY(QFileInfo::exists(query.value(0).toString()));
  }
  QSqlDatabase::removeDatabase("restore-check");
  ManualGameModel manual(targetPath);
  QCOMPARE(manual.count(), 1);
  QCOMPARE(manual.get(manualId).value("arguments").toStringList(), (QStringList{"", "literal argument"}));
  QVERIFY(!QFileInfo::exists(manual.get(manualId).value("executable").toString()));
}

void CoreTests::backupSnapshotConsolidatesLegacyPersonalState() {
  QTemporaryDir temp;
  const QString path = temp.filePath("legacy.sqlite");
  const QString cover = temp.filePath("cover.png");
  QImage image(64, 96, QImage::Format_RGB32); image.fill(Qt::green); QVERIFY(image.save(cover));
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", "backup-legacy-fixture");
    database.setDatabaseName(path); QVERIFY(database.open());
    QSqlQuery query(database);
    const QStringList statements{
      "CREATE TABLE games(app_id TEXT, favorite INTEGER, hidden INTEGER, title TEXT)",
      "INSERT INTO games VALUES('123', 1, 1, 'cached title not exported')",
      "CREATE TABLE lutris_games(id TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO lutris_games VALUES('lutris-1', 1, 0)",
      "CREATE TABLE heroic_games(app_id TEXT, runner TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO heroic_games VALUES('gog-1', 'gog-direct', 1, 0), ('epic-1', 'legendary', 0, 1)",
      "CREATE TABLE faugus_games(game_id TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO faugus_games VALUES('faugus-1', 1, 0)",
      "CREATE TABLE retroarch_games(game_id TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO retroarch_games VALUES('retro-1', 1, 0)",
      "CREATE TABLE pcsx2_games(path TEXT, serial TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO pcsx2_games VALUES('/games/disc.iso', 'SLES-123', 1, 0)",
      "CREATE TABLE ryujinx_games(game_id TEXT, flatpak_app_id TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO ryujinx_games VALUES('ryu-1', 'org.ryujinx.Ryujinx', 1, 0)",
      "CREATE TABLE battlenet_games(game_id TEXT, runner TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO battlenet_games VALUES('battle-1', 'wine', 1, 0)",
      "CREATE TABLE user_game_flags(source TEXT, runner TEXT, app_id TEXT, favorite INTEGER, hidden INTEGER)",
      "INSERT INTO user_game_flags VALUES('Steam', '', '123', 0, NULL)",
      "CREATE TABLE account_tokens(token TEXT)",
      "INSERT INTO account_tokens VALUES('fake-private-token-must-stay-out')",
      "CREATE TABLE artwork_overrides(source TEXT, runner TEXT, app_id TEXT, cover_path TEXT)"};
    for (const auto& statement : statements) QVERIFY2(query.exec(statement), qPrintable(query.lastError().text()));
    query.prepare("INSERT INTO artwork_overrides VALUES('Steam', '', '123', ?)"); query.addBindValue(cover); QVERIFY(query.exec());
  }
  QSqlDatabase::removeDatabase("backup-legacy-fixture");
  AppSettings settings(temp.filePath("settings.toml"));
  settings.setSteamId("76561198000000000");
  settings.setIgdbClientId("fakeprivateclient");
  settings.setRetroAchievementsUsername("private-user");
  QFile original(path); QVERIFY(original.open(QIODevice::ReadOnly)); const auto originalBytes = original.readAll(); original.close();
  BackupPayload snapshot;
  QString error;
  QVERIFY2(BackupSnapshot::capture(path, settings.backupSettings(), &snapshot, &error), qPrintable(error));
  QCOMPARE(snapshot.library.value("user_game_flags").toArray().size(), 9);
  QMap<QString, QJsonObject> flags;
  for (const auto& entry : snapshot.library.value("user_game_flags").toArray()) {
    const auto row = entry.toObject(); flags.insert(row.value("source").toString(), row);
  }
  QVERIFY(!flags.value("Steam").value("favorite").toBool());
  QVERIFY(flags.value("Steam").value("hidden").toBool());
  QCOMPARE(flags.value("GOG").value("runner").toString(), QString("gog-direct"));
  QCOMPARE(flags.value("PCSX2").value("app_id").toString(), QString("path:/games/disc.iso"));
  QCOMPARE(flags.value("PCSX2").value("runner").toString(), QString("SLES-123"));
  QCOMPARE(flags.value("Ryujinx").value("runner").toString(), QString("org.ryujinx.Ryujinx"));
  const auto serialized = QJsonDocument(snapshot.library).toJson() + QJsonDocument(snapshot.settings).toJson();
  QVERIFY(!serialized.contains("fake-private"));
  QVERIFY(!serialized.contains("fakeprivateclient"));
  QVERIFY(!serialized.contains("private-user"));
  QVERIFY(!serialized.contains("76561198000000000"));
  QVERIFY(!serialized.contains("cached title"));
  const auto artwork = snapshot.library.value("artwork_overrides").toArray().first().toObject();
  QVERIFY(artwork.value("cover_path").toString().startsWith("artwork/"));
  QVERIFY(artwork.value("hero_path").toString().isEmpty());
  QCOMPARE(snapshot.artwork.size(), 1);
  QVERIFY(original.open(QIODevice::ReadOnly)); QCOMPARE(original.readAll(), originalBytes); original.close();
  QVERIFY2(BackupArchive::write(temp.filePath("export.omakade-backup"), snapshot, &error), qPrintable(error));
  // A custom artwork file that has gone missing is dropped from the backup
  // rather than blocking every export; the library already falls back for it.
  QVERIFY(QFile::remove(cover));
  BackupPayload withoutCover;
  QVERIFY2(BackupSnapshot::capture(path, settings.backupSettings(), &withoutCover, &error), qPrintable(error));
  QVERIFY(withoutCover.library.value("artwork_overrides").toArray().isEmpty());
  QVERIFY(withoutCover.artwork.isEmpty());
  QCOMPARE(withoutCover.library.value("user_game_flags").toArray().size(), 9);
}

void CoreTests::backupArchiveRoundTripsAndRejectsInvalidContent() {
  QTemporaryDir temp;
  const QString path = temp.filePath("library.omakade-backup");
  QImage image(64, 32, QImage::Format_ARGB32);
  image.fill(QColor(30, 70, 110, 120));
  const QString imagePath = temp.filePath("source.png");
  QVERIFY(image.save(imagePath));
  QFile imageFile(imagePath); QVERIFY(imageFile.open(QIODevice::ReadOnly));
  const QByteArray imageBytes = imageFile.readAll();
  QString error;
  const QString art = BackupArchive::artworkName(imageBytes, &error);
  QVERIFY2(!art.isEmpty(), qPrintable(error));
  const QJsonObject manual{{"id", "manual-test"}, {"title", "Missing native game"},
      {"executable", "/missing/game/start.sh"}, {"directory", "/missing/game"},
      {"arguments", QJsonArray{"two words", "", "$literal"}}};
  BackupPayload original;
  original.createdAt = "2026-09-05T12:00:00Z";
  original.settings = {{"reduced_motion", true}, {"artwork_cache_limit_mb", 1024},
      {"gog_library_paths", QJsonArray{"/mnt/offline/GOG Games"}}};
  original.library = {
      {"user_game_flags", QJsonArray{QJsonObject{{"source", "Steam"}, {"runner", ""}, {"app_id", "123"}, {"favorite", true}, {"hidden", QJsonValue::Null}}}},
      {"manual_games", QJsonArray{QJsonObject{{"id", "manual-test"}, {"entry", QString::fromUtf8(QJsonDocument(manual).toJson(QJsonDocument::Compact))}, {"favorite", false}, {"hidden", false}, {"active", true}}}},
      {"artwork_overrides", QJsonArray{QJsonObject{{"source", "Steam"}, {"runner", ""}, {"app_id", "123"}, {"cover_path", art}, {"hero_path", ""}, {"logo_path", ""}}}},
      // Sources are a list now. A filter saved by an earlier build stored one name as a
      // string, and an archive holding one must still export and import.
      {"saved_filters", QJsonArray{
          QJsonObject{{"id", "list-filter"}, {"name", "Two sources"}, {"name_key", "two sources"},
              {"state_json", QString::fromUtf8(QJsonDocument(QJsonObject{{"version", 1},
                  {"search", ""}, {"mode", 0}, {"sort", 4}, {"availability", 0},
                  {"showHidden", false}, {"source", QJsonArray{"Steam", "Dolphin"}},
                  {"status", ""}, {"collection", ""}, {"tag", ""}}).toJson(QJsonDocument::Compact))}},
          QJsonObject{{"id", "legacy-filter"}, {"name", "One source"}, {"name_key", "one source"},
              {"state_json", QString::fromUtf8(QJsonDocument(QJsonObject{{"version", 1},
                  {"search", ""}, {"mode", 0}, {"sort", 0}, {"availability", 0},
                  {"showHidden", false}, {"source", "Steam"},
                  {"status", ""}, {"collection", ""}, {"tag", ""}}).toJson(QJsonDocument::Compact))}}}}};
  original.artwork.insert(art, imageBytes);
  QVERIFY2(BackupArchive::write(path, original, &error), qPrintable(error));
  BackupPayload restored;
  QVERIFY2(BackupArchive::read(path, &restored, &error), qPrintable(error));
  QCOMPARE(restored.library, original.library);
  QCOMPARE(restored.settings, original.settings);
  QCOMPARE(restored.artwork, original.artwork);
  QCOMPARE(restored.createdAt, original.createdAt);
  QVERIFY(QFile::remove(imagePath));
  QVERIFY(BackupArchive::read(path, &restored, &error));
  QVERIFY((QFileInfo(path).permissions() & (QFile::ReadOther | QFile::WriteOther)) == 0);
  QFile goodFile(path); QVERIFY(goodFile.open(QIODevice::ReadOnly)); const QByteArray before = goodFile.readAll(); goodFile.close();
  auto invalid = original;
  invalid.settings.insert("steam_api_key", "not-a-real-key");
  QVERIFY(!BackupArchive::write(path, invalid, &error));
  QVERIFY(goodFile.open(QIODevice::ReadOnly)); QCOMPARE(goodFile.readAll(), before); goodFile.close();
  invalid = original; invalid.artwork[art] = "not an image";
  QVERIFY(!BackupArchive::validate(invalid, &error));
  invalid = original; invalid.library.insert("achievement_summary", QJsonArray{});
  QVERIFY(!BackupArchive::validate(invalid, &error));
  invalid = original; invalid.artwork.clear();
  QVERIFY(!BackupArchive::validate(invalid, &error));
  invalid = original;
  auto flags = invalid.library.value("user_game_flags").toArray(); flags.append(flags.first());
  invalid.library.insert("user_game_flags", flags);
  QVERIFY(!BackupArchive::validate(invalid, &error));

  const auto rawArchive = [&](const QString& file, const QJsonObject& manifest, const QString& extraPath) {
    const QByteArray json = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    int code = 0;
    auto* zip = zip_open(QFile::encodeName(file).constData(), ZIP_CREATE | ZIP_TRUNCATE, &code);
    QVERIFY(zip != nullptr);
    auto* source = zip_source_buffer(zip, json.constData(), zip_uint64_t(json.size()), 0);
    QVERIFY(source != nullptr);
    QVERIFY(zip_file_add(zip, "manifest.json", source, ZIP_FL_ENC_UTF_8) >= 0);
    if (!extraPath.isEmpty()) {
      auto* extra = zip_source_buffer(zip, "unexpected", 10, 0);
      QVERIFY(extra != nullptr);
      QVERIFY(zip_file_add(zip, extraPath.toUtf8().constData(), extra, ZIP_FL_ENC_UTF_8) >= 0);
    }
    QCOMPARE(zip_close(zip), 0);
  };
  const QJsonObject emptyManifest{{"format", "omakade-backup"}, {"version", 1},
      {"createdAt", original.createdAt}, {"library", QJsonObject{}}, {"settings", QJsonObject{}}, {"artwork", QJsonArray{}}};
  const QString badPath = temp.filePath("bad.zip");
  rawArchive(badPath, emptyManifest, "unexpected.txt");
  restored = original;
  QVERIFY(!BackupArchive::read(badPath, &restored, &error));
  QCOMPARE(restored.library, original.library); // Invalid reads never replace the caller's payload.
  auto future = emptyManifest;
  future.insert("version", 3);
  rawArchive(badPath, future, {});
  QVERIFY(!BackupArchive::read(badPath, &restored, &error));
  writeFile(badPath, before.left(before.size() / 2));
  QVERIFY(!BackupArchive::read(badPath, &restored, &error));
}

void CoreTests::completionWorkflowPersistsAtLibraryScale() {
  QTemporaryDir original, restored;
  const QString path = original.filePath("library.sqlite");
  QString savedId;
  {
    MockGameModel source(nullptr, 1000);
    UnifiedGameModel model(path);
    model.addSourceModel(&source);
    LibraryFilterModel filter;
    filter.setSourceModel(&model);
    filter.setShowHidden(true);
    QCOMPARE(filter.rowCount(), 1000);
    filter.selectAllFiltered();
    QCOMPARE(filter.selectionCount(), 1000);
    QVERIFY(filter.applyBulkChanges({{"favorite", true}, {"hidden", false},
        {"status", "backlog"}, {"tagsAdd", "weekend"},
        {"collection", "Large library"}, {"collectionIncluded", true}}));
    QCOMPARE(filter.selectionCount(), 0);
    QVERIFY(filter.linkGames(filter.indexOf("Demo", "", "demo-0"), "Demo", "", "demo-1"));
    QCOMPARE(filter.rowCount(), 999);
    const int linked = filter.indexOf("Demo", "", "demo-0");
    QVERIFY(filter.setPreferredInstallation(linked, "Demo", "", "demo-1"));
    QImage image(32, 64, QImage::Format_ARGB32);
    image.fill(QColor(20, 40, 60, 100));
    const QString artwork = original.filePath("chosen.png");
    QVERIFY(image.save(artwork));
    for (const QString& slot : {QString("cover"), QString("hero"), QString("logo")})
      QVERIFY(filter.setCustomArtwork(linked, slot, QUrl::fromLocalFile(artwork)));
    QVERIFY(QFile::remove(artwork));
    filter.setMode(LibraryFilterModel::Mode::Favorites);
    filter.setCollectionFilter("Large library");
    filter.setTagFilter("weekend");
    filter.setCompletionFilter("backlog");
    filter.setSortMode(LibraryFilterModel::SortMode::RecentlyPlayed);
    savedId = filter.saveCurrentFilter("Large weekend library");
    QVERIFY(!savedId.isEmpty());
  }
  BackupPayload payload;
  QString error;
  QVERIFY2(BackupSnapshot::capture(path, {}, &payload, &error), qPrintable(error));
  QCOMPARE(payload.library.value("game_organization").toArray().size(), 1000);
  const QString archive = original.filePath("library.omakade-backup");
  QVERIFY2(BackupArchive::write(archive, payload, &error), qPrintable(error));
  BackupPayload imported;
  QVERIFY2(BackupArchive::read(archive, &imported, &error), qPrintable(error));
  const QString restoredPath = restored.filePath("library.sqlite");
  QVERIFY2(BackupDatabase::restore(restoredPath, imported, BackupDatabase::Mode::Replace, &error),
           qPrintable(error));
  for (const QString& database : {path, restoredPath}) {
    MockGameModel source(nullptr, 1000);
    UnifiedGameModel model(database);
    model.addSourceModel(&source);
    LibraryFilterModel filter;
    filter.setSourceModel(&model);
    QVERIFY(filter.applySavedFilter(savedId));
    QCOMPARE(filter.rowCount(), 999);
    for (int row = 0; row < filter.rowCount(); ++row) {
      const auto game = filter.get(row);
      QVERIFY(game.value("favorite").toBool());
      QCOMPARE(game.value("completionStatus").toString(), QString("backlog"));
      QVERIFY(game.value("tags").toStringList().contains("weekend"));
      QVERIFY(game.value("collections").toStringList().contains("Large library"));
    }
    const int linked = filter.indexOf("Demo", "", "demo-0");
    const auto game = filter.get(linked);
    for (const QString& flag : {QString("customCover"), QString("customHero"), QString("customLogo")})
      QVERIFY(game.value(flag).toBool());
    bool preferred = false;
    for (const auto& item : filter.installations(linked)) {
      const auto installation = item.toMap();
      if (installation.value("appId").toString() == "demo-1")
        preferred = installation.value("preferred").toBool();
    }
    QVERIFY(preferred);
    QString previous;
    for (int pick = 0; pick < 25; ++pick) {
      const int row = filter.pickRandomGame();
      QVERIFY(row >= 0);
      const QString id = filter.get(row).value("appId").toString();
      QVERIFY(id != previous);
      previous = id;
    }
  }
}

void CoreTests::bulkOrganizationIsAtomicAndPreservesSelection() {
  QTemporaryDir temp;
  const QString path = temp.filePath("library.sqlite");
  {
    MockGameModel source(nullptr, 4);
    UnifiedGameModel model(path);
    model.addSourceModel(&source);
    LibraryFilterModel filter;
    filter.setSourceModel(&model);
    QVERIFY(filter.createCollection("Focus"));
    QVERIFY(filter.setCollectionMembership(0, "Focus", true));
    QVERIFY(filter.setCollectionMembership(1, "Focus", true));
    QVERIFY(filter.setTags(0, "old, keep"));
    filter.setCollectionFilter("Focus");
    filter.selectAllFiltered();
    QCOMPARE(filter.selectionCount(), 2);
    filter.setSortMode(LibraryFilterModel::SortMode::Playtime);
    QVERIFY(filter.isSelected(0)); QVERIFY(filter.isSelected(1));
    filter.setCollectionFilter({});
    QCOMPARE(filter.rowCount(), 4);
    QCOMPARE(filter.selectionCount(), 2);
    const auto before0 = filter.get(filter.indexOf("Demo", "", "demo-0"));
    const auto before1 = filter.get(filter.indexOf("Demo", "", "demo-1"));
    {
      auto database = QSqlDatabase::addDatabase("QSQLITE", "bulk-failure-fixture");
      database.setDatabaseName(path);
      QVERIFY(database.open());
      QSqlQuery query(database);
      QVERIFY(query.exec("CREATE TRIGGER fail_batch BEFORE INSERT ON user_game_flags "
          "WHEN (SELECT count(*) FROM user_game_flags) > 0 BEGIN SELECT RAISE(ABORT, 'injected failure'); END"));
      QVERIFY(!filter.applyBulkChanges({{"favorite", true}, {"status", "completed"}}));
      QCOMPARE(filter.selectionCount(), 2);
      QCOMPARE(filter.get(filter.indexOf("Demo", "", "demo-0")), before0);
      QCOMPARE(filter.get(filter.indexOf("Demo", "", "demo-1")), before1);
      QVERIFY(query.exec("SELECT count(*) FROM user_game_flags"));
      QVERIFY(query.next()); QCOMPARE(query.value(0).toInt(), 0);
      query.finish();
      QVERIFY(query.exec("DROP TRIGGER fail_batch"));
    }
    QSqlDatabase::removeDatabase("bulk-failure-fixture");
    QVERIFY(filter.applyBulkChanges({{"favorite", true}, {"status", "completed"},
        {"tagsAdd", "new"}, {"tagsRemove", "old"}, {"collection", "Weekend"}, {"collectionIncluded", true}}));
    QCOMPARE(filter.selectionCount(), 0);
    for (const QString& id : {QStringLiteral("demo-0"), QStringLiteral("demo-1")}) {
      const auto game = filter.get(filter.indexOf("Demo", "", id));
      QVERIFY(game.value("favorite").toBool());
      QCOMPARE(game.value("completionStatus").toString(), QString("completed"));
      QVERIFY(game.value("tags").toStringList().contains("new"));
      QVERIFY(!game.value("tags").toStringList().contains("old"));
      QVERIFY(game.value("collections").toStringList().contains("Focus"));
      QVERIFY(game.value("collections").toStringList().contains("Weekend"));
    }
    QVERIFY(filter.get(filter.indexOf("Demo", "", "demo-0")).value("tags").toStringList().contains("keep"));
    QVERIFY(!filter.get(filter.indexOf("Demo", "", "demo-2")).value("favorite").toBool());
    filter.toggleFavorite(filter.indexOf("Demo", "", "demo-0"));
    QVERIFY(!filter.get(filter.indexOf("Demo", "", "demo-0")).value("favorite").toBool());
    filter.setCollectionFilter("Focus");
    filter.selectAllFiltered();
    QVERIFY(filter.linkGames(filter.indexOf("Demo", "", "demo-0"), "Demo", "", "demo-1"));
    QCOMPARE(filter.selectionCount(), 1);
    QVERIFY(filter.applyBulkChanges({{"hidden", true}}));
    QCOMPARE(filter.rowCount(), 0);
    filter.setMode(LibraryFilterModel::Mode::Hidden);
    QCOMPARE(filter.rowCount(), 1);
    filter.toggleHidden(0);
    QCOMPARE(filter.rowCount(), 0);
    filter.setMode(LibraryFilterModel::Mode::All);
    QCOMPARE(filter.rowCount(), 1);
    QVERIFY(filter.unlinkGames(0));
    QCOMPARE(filter.rowCount(), 2);
    filter.selectAllFiltered();
    QVERIFY(!filter.applyBulkChanges({{"favorite", "false"}}));
    QCOMPARE(filter.selectionCount(), 2);
    QVERIFY(filter.applyBulkChanges({{"collection", "Focus"}, {"collectionIncluded", false}}));
    QCOMPARE(filter.rowCount(), 0);
  }
  {
    MockGameModel source(nullptr, 4);
    UnifiedGameModel model(path);
    model.addSourceModel(&source);
    LibraryFilterModel filter;
    filter.setSourceModel(&model);
    QCOMPARE(filter.rowCount(), 4);
    const auto first = filter.get(filter.indexOf("Demo", "", "demo-0"));
    QVERIFY(!first.value("favorite").toBool());
    QVERIFY(!first.value("hidden").toBool());
    QCOMPARE(first.value("completionStatus").toString(), QString("completed"));
    QVERIFY(first.value("collections").toStringList().contains("Weekend"));
    QVERIFY(!first.value("collections").toStringList().contains("Focus"));
    filter.toggleSelection(filter.indexOf("Demo", "", "demo-3"));
    QVERIFY(filter.applyBulkChanges({{"tagsAdd", "first tag"}}));
    const auto fresh = filter.get(filter.indexOf("Demo", "", "demo-3"));
    QVERIFY(fresh.value("completionStatus").toString().isEmpty());
    QVERIFY(fresh.value("tags").toStringList().contains("first tag"));
    ManualGameModel manual(path);
    const QString executable = temp.filePath("bulk-native.sh");
    writeFile(executable, "#!/bin/sh\nexit 0\n");
    QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const QString id = manual.saveEntry({{"title", "Zebra"}, {"executable", executable},
        {"directory", temp.path()}, {"arguments", QStringList{}}});
    QVERIFY(!id.isEmpty());
    model.addSourceModel(&manual);
    filter.toggleSelection(filter.indexOf("Manual", "", id));
    auto edited = manual.get(id);
    edited.insert("title", "A new title");
    QCOMPARE(manual.saveEntry(edited), id); // Rebuilds the source model and reorders the proxy.
    QCOMPARE(filter.selectionCount(), 1);
    QVERIFY(filter.isSelected(filter.indexOf("Manual", "", id)));
    QVERIFY(manual.removeEntry(id));
    QVERIFY(!filter.applyBulkChanges({{"favorite", true}}));
    QCOMPARE(filter.selectionCount(), 1); // Missing identities never turn into edits to a different row.
    filter.clearSelection();
  }
}

void CoreTests::savedFiltersPersistAndPreserveQueries() {
  QTemporaryDir temp;
  QString id;
  QVariantMap expected;
  {
    MockGameModel source(nullptr, 4);
    UnifiedGameModel model(temp.filePath("library.sqlite"));
    model.addSourceModel(&source);
    LibraryFilterModel filter;
    filter.setSourceModel(&model);
    QVERIFY(filter.createCollection("Weekend"));
    QVERIFY(filter.setCollectionMembership(0, "Weekend", true));
    QVERIFY(filter.setTags(0, "short, relaxing"));
    QVERIFY(filter.setCompletionStatus(0, "backlog"));
    filter.setSearchText("Aster");
    filter.setSourceFilter("Demo");
    filter.setCollectionFilter("Weekend");
    filter.setTagFilter("short");
    filter.setCompletionFilter("backlog");
    filter.setSortMode(LibraryFilterModel::SortMode::Installed);
    filter.setAvailability(LibraryFilterModel::Availability::AllGames);
    filter.setShowHidden(true);
    QCOMPARE(filter.rowCount(), 1);
    expected = filter.filterState();
    QCOMPARE(expected.value("sort").toInt(), 5);
    id = filter.saveCurrentFilter(" Weekend picks ");
  // Names follow the same control-character rule the backup validator applies.
  QVERIFY(filter.saveCurrentFilter(QStringLiteral("bad\u0085name")).isEmpty());
  QVERIFY(filter.saveCurrentFilter(QString(PersonalDataRules::kMaxFilterNameLength + 1, QLatin1Char('n'))).isEmpty());
    QVERIFY(!id.isEmpty());
    QVERIFY(filter.saveCurrentFilter("WEEKEND PICKS").isEmpty());
    QVERIFY(filter.saveCurrentFilter(" ").isEmpty());
    QVERIFY(filter.saveCurrentFilter("bad\nname").isEmpty());
    QCOMPARE(filter.savedFilters().size(), 1);
    filter.setSearchText("no game");
    filter.setMode(LibraryFilterModel::Mode::Hidden);
    QVERIFY(filter.applySavedFilter(id));
    QCOMPARE(filter.filterState(), expected);
    QCOMPARE(filter.filterState().value("sort").toInt(), 5);
    QCOMPARE(filter.rowCount(), 1);
    QVERIFY(filter.renameSavedFilter(id, "Quiet weekend"));
    QCOMPARE(filter.savedFilters().first().toMap().value("id").toString(), id);
    QCOMPARE(filter.savedFilters().first().toMap().value("name").toString(), QString("Quiet weekend"));
  }
  {
    MockGameModel source(nullptr, 4);
    UnifiedGameModel model(temp.filePath("library.sqlite"));
    model.addSourceModel(&source);
    LibraryFilterModel filter;
    filter.setSourceModel(&model);
    QVERIFY(filter.applySavedFilter(id));
    QCOMPARE(filter.filterState(), expected);
    QCOMPARE(filter.rowCount(), 1);
    QVERIFY(filter.deleteCollection("Weekend"));
    QVERIFY(filter.applySavedFilter(id));
    QCOMPARE(filter.collectionFilter(), QString("Weekend"));
    QCOMPARE(filter.rowCount(), 0);
    QVERIFY(filter.savedFilterMessage().contains("Weekend"));
    QVERIFY(filter.createCollection("Weekend"));
    filter.setCollectionFilter({});
    QVERIFY(filter.setCollectionMembership(0, "Weekend", true));
    QVERIFY(filter.applySavedFilter(id));
    QCOMPARE(filter.rowCount(), 1);
    QVERIFY(filter.savedFilterMessage().isEmpty());
    // Several source chips at once round trip, since a saved filter stores the whole selection.
    filter.setSourceFilters({QStringLiteral("Demo"), QStringLiteral("Mock")});
    const QVariantMap multiple = filter.filterState();
    const QString multipleId = filter.saveCurrentFilter(QStringLiteral("Two sources"));
    QVERIFY(!multipleId.isEmpty());
    filter.setSourceFilters({});
    QVERIFY(filter.applySavedFilter(multipleId));
    QCOMPARE(filter.sourceFilters(), QStringList({QStringLiteral("Demo"), QStringLiteral("Mock")}));
    QCOMPARE(filter.filterState(), multiple);
    // A filter saved before sources became multi-select stored one name as a bare string.
    // It still applies, rather than being reported as an unsupported format.
    QVariantMap legacy = expected;
    legacy.insert(QStringLiteral("source"), QStringLiteral("Demo"));
    QVERIFY(model.saveFilter(QStringLiteral("legacy"), QStringLiteral("Legacy format"), legacy));
    filter.setSourceFilters({});
    QVERIFY(filter.applySavedFilter(QStringLiteral("legacy")));
    QCOMPARE(filter.sourceFilters(), QStringList{QStringLiteral("Demo")});
    QVERIFY(filter.savedFilterMessage().isEmpty());
    // An Emulated filter saved before Lichii joined the group still reads as Emulated.
    QStringList olderEmulated = LibraryFilterModel::emulatorSources();
    olderEmulated.removeAll(QStringLiteral("Lichii"));
    QVariantMap emulated = expected;
    emulated.insert(QStringLiteral("source"), olderEmulated);
    QVERIFY(model.saveFilter(QStringLiteral("emulated"), QStringLiteral("Emulated"), emulated));
    QVERIFY(filter.applySavedFilter(QStringLiteral("emulated")));
    QCOMPARE(filter.sourceFilter(), QStringLiteral("Emulated"));
    QVERIFY(filter.sourceFilters().contains(QStringLiteral("Lichii")));
    QVariantMap future = expected;
    future.insert("version", 999);
    QVERIFY(model.saveFilter("future", "Future format", future));
    const QVariantMap before = filter.filterState();
    QVERIFY(!filter.applySavedFilter("future"));
    QCOMPARE(filter.filterState(), before);
    QVERIFY(!filter.renameSavedFilter(id, "Future format"));
    QVERIFY(filter.removeSavedFilter(id));
    QVERIFY(!filter.removeSavedFilter(id));
    QCOMPARE(filter.filterState(), before); // Deleting a saved view does not alter the current query.
    QVERIFY(!filter.applySavedFilter(id));
  }
}

void CoreTests::randomPickRespectsFiltersAndLinkedIdentity() {
  QTemporaryDir temp;
  MockGameModel source(nullptr, 4, true);
  UnifiedGameModel model(temp.filePath("library.sqlite"));
  model.addSourceModel(&source);
  LibraryFilterModel filter;
  filter.setSourceModel(&model);
  filter.setAvailability(LibraryFilterModel::Availability::AllGames);
  QString previous;
  for (int i = 0; i < 30; ++i) {
    const int row = filter.pickRandomGame();
    QVERIFY(row >= 0);
    const auto game = filter.get(row);
    QVERIFY(game.value("installed").toBool());
    QVERIFY(game.value("appId").toString() != previous);
    previous = game.value("appId").toString();
  }
  filter.setSearchText("Black Meridian");
  QCOMPARE(filter.rowCount(), 1);
  QCOMPARE(filter.pickRandomGame(), 0);
  QCOMPARE(filter.pickRandomGame(), 0);
  filter.setSearchText({});
  filter.setAvailability(LibraryFilterModel::Availability::ReadyToInstall);
  QCOMPARE(filter.pickRandomGame(), -1);
  filter.setAvailability(LibraryFilterModel::Availability::Installed);
  QVERIFY(filter.linkGames(0, "Demo", "", "demo-2"));
  QCOMPARE(filter.rowCount(), 2);
  previous.clear();
  for (int i = 0; i < 20; ++i) {
    const int row = filter.pickRandomGame();
    QVERIFY(row >= 0);
    const QString id = filter.get(row).value("appId").toString();
    QVERIFY(id != previous);
    previous = id;
    filter.setSortMode(i % 2 ? LibraryFilterModel::SortMode::Title : LibraryFilterModel::SortMode::Playtime);
  }
  filter.setSearchText("no matching game");
  QCOMPARE(filter.pickRandomGame(), -1);

  ManualGameModel manual(temp.filePath("manual.sqlite"));
  const QString executable = temp.filePath("game.sh");
  writeFile(executable, "#!/bin/sh\nexit 0\n");
  QVERIFY(QFile::setPermissions(executable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  QVERIFY(!manual.saveEntry({{"title", "Manual pick"}, {"executable", executable},
      {"directory", temp.path()}, {"arguments", QStringList{}}}).isEmpty());
  UnifiedGameModel manualLibrary(temp.filePath("manual.sqlite"));
  manualLibrary.addSourceModel(&manual);
  LibraryFilterModel manualFilter;
  manualFilter.setSourceModel(&manualLibrary);
  QCOMPARE(manualFilter.pickRandomGame(), 0);
  manualFilter.toggleHidden(0);
  QCOMPARE(manualFilter.pickRandomGame(), -1);
  manualFilter.setMode(LibraryFilterModel::Mode::Hidden);
  QCOMPARE(manualFilter.pickRandomGame(), 0); // Explicit hidden filter is respected.
  QVERIFY(QFile::remove(executable));
  QCOMPARE(manualFilter.pickRandomGame(), -1);
}

void CoreTests::customCoverPersistsAndResets() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  const QString source = directory.path() + QStringLiteral("/cover.png");
  QImage image(20, 30, QImage::Format_RGB32);
  image.fill(Qt::red);
  QVERIFY(image.save(source));

  {
    MockGameModel demo(nullptr, 1);
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
    LibraryFilterModel library;
    library.setSourceModel(&games);
    QVERIFY(library.setCustomCover(0, QUrl::fromLocalFile(source)));
    const QVariantMap game = library.get(0);
    QVERIFY(game.value(QStringLiteral("customCover")).toBool());
    QVERIFY(
        QFileInfo(QUrl(game.value(QStringLiteral("coverPath")).toString()).toLocalFile()).isFile());
  }

  MockGameModel demo(nullptr, 1);
  UnifiedGameModel games(database);
  games.addSourceModel(&demo);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  QVERIFY(library.get(0).value(QStringLiteral("customCover")).toBool());
  QVERIFY(library.resetCustomCover(0));
  QVERIFY(!library.get(0).value(QStringLiteral("customCover")).toBool());
  writeFile(directory.path() + QStringLiteral("/invalid.png"), "not an image");
  QVERIFY(!library.setCustomCover(
      0, QUrl::fromLocalFile(directory.path() + QStringLiteral("/invalid.png"))));
}

void CoreTests::explicitLinksPersistAndPreserveInstallations() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString dataRoot = directory.path() + QStringLiteral("/lutris");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createLutrisFixture(dataRoot);
  const QString installedPath = directory.path() + QStringLiteral("/installed");
  QVERIFY(QDir().mkpath(installedPath));
  const QString fixtureConnection = QStringLiteral("preference-fixture");
  {
    QSqlDatabase fixture = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), fixtureConnection);
    fixture.setDatabaseName(dataRoot + QStringLiteral("/pga.db"));
    QVERIFY(fixture.open());
    QSqlQuery update(fixture);
    update.prepare(QStringLiteral("UPDATE games SET directory = ? WHERE id = 7"));
    update.addBindValue(installedPath);
    QVERIFY(update.exec());
  }
  QSqlDatabase::removeDatabase(fixtureConnection);

  {
    MockGameModel demo(nullptr, 2);
    LutrisGameModel lutris(database);
    lutris.refreshFromDatabases({dataRoot + QStringLiteral("/pga.db")});
    UnifiedGameModel games(database);
    games.addSourceModel(&demo);
    games.addSourceModel(&lutris);
    QCOMPARE(games.rowCount(), 3);
    QCOMPARE(games.linkCandidates(0, QStringLiteral("Signal")).size(), 1);
    QVERIFY(games.linkGames(0, QStringLiteral("Lutris"), QString{}, QStringLiteral("7")));
    QCOMPARE(games.rowCount(), 2);
    QVERIFY(games.data(games.index(0), GameRoles::Linked).toBool());
    QCOMPARE(games.data(games.index(0), GameRoles::LinkedSources).toString(),
             QStringLiteral("Demo + Lutris"));
    const QVariantList installations = games.installations(0);
    QCOMPARE(installations.size(), 2);
    QCOMPARE(installations.at(0).toMap().value(QStringLiteral("source")).toString(),
             QStringLiteral("Demo"));
    QCOMPARE(installations.at(1).toMap().value(QStringLiteral("source")).toString(),
             QStringLiteral("Lutris"));
    QCOMPARE(installations.at(1).toMap().value(QStringLiteral("appId")).toString(),
             QStringLiteral("7"));
    QVERIFY(!games.setPreferredInstallation(0, QStringLiteral("Lutris"), QString{},
                                            QStringLiteral("missing")));
    LibraryFilterModel preferenceView;
    preferenceView.setSourceModel(&games);
    preferenceView.setSourceFilter(QStringLiteral("Lutris"));
    QCOMPARE(preferenceView.rowCount(), 1);
    QVERIFY(preferenceView.setPreferredInstallation(0, QStringLiteral("Lutris"), QString{},
                                                    QStringLiteral("7")));
    QVERIFY(games.installations(0).at(1).toMap().value(QStringLiteral("preferred")).toBool());
    QCOMPARE(games.preferredInstallation(0).value(QStringLiteral("source")).toString(),
             QStringLiteral("Lutris"));
    QVERIFY(QDir().rmdir(installedPath));
    QVERIFY(games.installations(0)
                .at(0)
                .toMap()
                .value(QStringLiteral("preferredUnavailable"))
                .toBool());
    QVERIFY(QDir().mkpath(installedPath));
    QCOMPARE(games.preferredInstallation(0).value(QStringLiteral("source")).toString(),
             QStringLiteral("Lutris"));
    const QStringList bothSources{QStringLiteral("Demo"), QStringLiteral("Lutris")};
    QCOMPARE(preferenceView.librarySources(), bothSources);
    games.setSourceEnabled(QStringLiteral("Lutris"), false);
    // Lutris only had a linked installation, so it leaves the source list with no row removed.
    QCOMPARE(preferenceView.librarySources(), QStringList{QStringLiteral("Demo")});
    QVERIFY(games.installations(0)
                .at(0)
                .toMap()
                .value(QStringLiteral("preferredUnavailable"))
                .toBool());
    games.setSourceEnabled(QStringLiteral("Lutris"), true);
    QCOMPARE(preferenceView.librarySources(), bothSources);
    QVERIFY(games.installations(0).at(1).toMap().value(QStringLiteral("preferred")).toBool());
    QVERIFY(!games.installations(0)
                 .at(1)
                 .toMap()
                 .value(QStringLiteral("preferredUnavailable"))
                 .toBool());
    games.setSourceEnabled(QStringLiteral("Demo"), false);
    QCOMPARE(games.rowCount(), 1);
    QCOMPARE(games.data(games.index(0), GameRoles::Source).toString(), QStringLiteral("Lutris"));
    QCOMPARE(games.installations(0).size(), 1);
    games.setSourceEnabled(QStringLiteral("Demo"), true);
    QCOMPARE(games.rowCount(), 2);
    QVERIFY(games.setCompletionStatus(0, QStringLiteral("completed")));
    QVERIFY(games.setTags(0, QStringLiteral("cross-platform")));
    QVERIFY(games.createCollection(QStringLiteral("Finished")));
    QVERIFY(games.setCollectionMembership(0, QStringLiteral("Finished"), true));
    for (const QVariant& installation : games.installations(0)) {
      QCOMPARE(installation.toMap().value(QStringLiteral("completionStatus")).toString(),
               QStringLiteral("completed"));
      QCOMPARE(installation.toMap().value(QStringLiteral("tags")).toStringList(),
               QStringList({QStringLiteral("cross-platform")}));
      QCOMPARE(installation.toMap().value(QStringLiteral("collections")).toStringList(),
               QStringList({QStringLiteral("Finished")}));
    }
    games.toggleFavorite(0);
    QVERIFY(!demo.data(demo.index(0), GameRoles::Favorite).toBool());

    LibraryFilterModel library;
    library.setSourceModel(&games);
    library.setSourceFilter(QStringLiteral("Lutris"));
    QCOMPARE(library.rowCount(), 1);
    QVERIFY(library.get(0).value(QStringLiteral("linked")).toBool());
    library.setSearchText(QStringLiteral("no-linked-launch-match"));
    QCOMPARE(library.rowCount(), 0);
    QVERIFY(library.recordLaunchByIdentity(QStringLiteral("Lutris"), QString{}, QStringLiteral("7")));
  }

  MockGameModel demo(nullptr, 2);
  LutrisGameModel lutris(database);
  lutris.refreshFromDatabases({dataRoot + QStringLiteral("/pga.db")});
  UnifiedGameModel games(database);
  games.addSourceModel(&demo);
  games.addSourceModel(&lutris);
  QCOMPARE(games.rowCount(), 2);
  QCOMPARE(games.installations(0).size(), 2);
  QCOMPARE(games.data(games.index(0), GameRoles::CompletionStatus).toString(),
           QStringLiteral("completed"));
  QCOMPARE(games.data(games.index(0), GameRoles::Collections).toStringList(),
           QStringList({QStringLiteral("Finished")}));
  QVERIFY(games.installations(0).at(1).toMap().value(QStringLiteral("preferred")).toBool());
  // Explicit CLI requests still select their named source, regardless of the default.
  QCOMPARE(
      PlayRequest::findInstallation(games, LaunchKey::parse(QStringLiteral("Demo::demo-0")), nullptr)
          .value(QStringLiteral("source")).toString(), QStringLiteral("Demo"));
  QCOMPARE(
      PlayRequest::findInstallation(games, LaunchKey::parse(QStringLiteral("Lutris::7")), nullptr)
          .value(QStringLiteral("source"))
          .toString(),
      QStringLiteral("Lutris"));
  QVERIFY(games.unlinkGames(0));
  QCOMPARE(games.rowCount(), 3);
  QVERIFY(games.linkGames(0, QStringLiteral("Lutris"), QString{}, QStringLiteral("7")));
  for (const QVariant& value : games.installations(0)) {
    QVERIFY(!value.toMap().value(QStringLiteral("preferred")).toBool());
  }
  QVERIFY(
      games.setPreferredInstallation(0, QStringLiteral("Lutris"), QString{}, QStringLiteral("7")));
  // Merging another game into the group retains the group's existing default.
  const QVariantMap third = games.installations(1).first().toMap();
  QVERIFY(games.linkGames(0, third.value(QStringLiteral("source")).toString(),
                          third.value(QStringLiteral("runner")).toString(),
                          third.value(QStringLiteral("appId")).toString()));
  QCOMPARE(games.rowCount(), 1);
  int defaults = 0;
  for (const QVariant& value : games.installations(0)) {
    if (value.toMap().value(QStringLiteral("preferred")).toBool()) {
      ++defaults;
      QCOMPARE(value.toMap().value(QStringLiteral("source")).toString(), QStringLiteral("Lutris"));
    }
  }
  QCOMPARE(defaults, 1);
}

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
                                             {QStringLiteral("-c"), QStringLiteral("sleep 3 & exit 0")})));
  QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
  QTest::qWait(100);
  QCOMPARE(closed.count(), 2);
  QCOMPARE(mangoConfigs().size(), 1);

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
  writeFile(script, "#!/bin/sh\nyes 'a noisy line of game output' | head -c 3000000\nsleep 1.5\n");
  QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const QString id = QStringLiteral("noisy");
  const QString log = GameLauncher::launchLogPath(QStringLiteral("Manual"), id);
  GameLauncher launcher;
  QVERIFY(launcher.launch(QStringLiteral("Manual"), id, false, {}, {},
                          manualLaunchTarget(id, script, directory.path())));
  QTRY_VERIFY_WITH_TIMEOUT(readAll(log).startsWith("--- Omakade removed older output"), 5000);
  QVERIFY(QFileInfo(log).size() <= GameLauncher::kLaunchLogCap);
  QVERIFY(readAll(log).contains("a noisy line of game output\n"));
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

void CoreTests::launcherGamesPreserveCacheAndLaunchSafely() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString executable = directory.path() + QStringLiteral("/synthetic launcher");
  writeFile(executable, "#!/bin/sh\nprintf '%s\\n' \"$PWD\" \"$@\" > launch-result.txt\nsleep 1\n");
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
    QTRY_VERIFY_WITH_TIMEOUT(!launcher.gameRunning(), 5000);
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
  writeFile(executable, "#!/bin/sh\nprintf '%s\\n' \"$PWD\" \"$@\" > launch-result.txt\nsleep 1\n");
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
  QVERIFY(QString::fromUtf8(settings.readAll()).contains(QStringLiteral("Counts.inStatus(modelData.status)")));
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
           QStringList({QStringLiteral("-fullscreen"), QStringLiteral("/games/Crash.iso")}));
  const LaunchCommand flatpak =
      GameLauncher::pcsx2Command(QStringLiteral("path:/games/Crash.iso"), false, true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.at(1), QStringLiteral("net.pcsx2.PCSX2"));
  QCOMPARE(flatpak.arguments.constLast(), QStringLiteral("/games/Crash.iso"));
  // ELF entries must receive -elf <file>.
  const LaunchCommand elf =
      GameLauncher::pcsx2Command(QStringLiteral("path:/games/homebrew.elf"), true, false);
  QCOMPARE(elf.arguments, QStringList({QStringLiteral("-fullscreen"), QStringLiteral("-elf"),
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
  QTest::qWait(2300);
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

void CoreTests::gameLauncherEffectivePathMatchesPlanResolution() {
  QVariantMap cemu{{QStringLiteral("source"), QStringLiteral("Cemu")},
                   {QStringLiteral("system"), QStringLiteral("wiiu")},
                   {QStringLiteral("installPath"), QStringLiteral("/games/old.wud")},
                   {QStringLiteral("launchTarget"), QStringLiteral("/games/title.rpx")}};
  QCOMPARE(GameLauncher::effectivePath(cemu, {}), QStringLiteral("/games/title.rpx"));
  QCOMPARE(GameLauncher::effectivePath(cemu, {{QStringLiteral("path"), QStringLiteral("/games/new.rpx")}}),
           QStringLiteral("/games/new.rpx"));
  QVariantMap retroArch{{QStringLiteral("source"), QStringLiteral("RetroArch")},
                        {QStringLiteral("system"), QStringLiteral("snes")},
                        {QStringLiteral("installPath"), QStringLiteral("/games/chrono.sfc")},
                        {QStringLiteral("launchTarget"), QStringLiteral("/cores/snes9x_libretro.so")}};
  QCOMPARE(GameLauncher::effectivePath(retroArch, {}), QStringLiteral("/games/chrono.sfc"));
  QVariantMap manual{{QStringLiteral("source"), QStringLiteral("Manual")},
                     {QStringLiteral("appId"), QStringLiteral("path:/games/manual.exe")}};
  QCOMPARE(GameLauncher::effectivePath(manual, {}), QStringLiteral("/games/manual.exe"));
}

void CoreTests::xeniaLaunchForcesX11OnWayland() {
  // Xenia on Wayland creates a GTK window but only an XCB Vulkan surface, which hangs grey,
  // so the launch environment pins X11 for the emulator.
  const QProcessEnvironment base;
  const QProcessEnvironment wayland = GameLauncher::xeniaLaunchEnvironment(base, true);
  QCOMPARE(wayland.value(QStringLiteral("GDK_BACKEND")), QStringLiteral("x11"));
  QCOMPARE(wayland.value(QStringLiteral("SDL_VIDEODRIVER")), QStringLiteral("x11"));
  // Other sessions are untouched.
  const QProcessEnvironment native = GameLauncher::xeniaLaunchEnvironment(base, false);
  QVERIFY(native.value(QStringLiteral("GDK_BACKEND")).isEmpty());
  QVERIFY(native.value(QStringLiteral("SDL_VIDEODRIVER")).isEmpty());
  // An explicit user override is respected.
  QProcessEnvironment overridden;
  overridden.insert(QStringLiteral("GDK_BACKEND"), QStringLiteral("wayland"));
  QCOMPARE(GameLauncher::xeniaLaunchEnvironment(overridden, true)
               .value(QStringLiteral("GDK_BACKEND")),
           QStringLiteral("wayland"));
}

void CoreTests::consolePortalsGroupRetroArchRomsAndCanFlatten() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  const QString snes = directory.path() + QStringLiteral("/roms/Chrono Trigger.sfc");
  const QString nes = directory.path() + QStringLiteral("/roms/Metroid.nes");
  const QString switchRom = directory.path() + QStringLiteral("/roms/Zelda.nsp");
  writeFile(snes, "sfc");
  writeFile(nes, "nes");
  writeFile(switchRom, "nsp");
  writeFile(root + QStringLiteral("/retroarch.cfg"),
            QStringLiteral("playlist_directory = \"%1/playlists\"\n").arg(root).toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - SNES.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Chrono Trigger","db_name":"Nintendo - SNES.lpl"}]})json")
                .arg(snes)
                .toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - NES.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Metroid","db_name":"Nintendo - NES.lpl"}]})json")
                .arg(nes)
                .toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - Nintendo Switch.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Zelda","db_name":"Nintendo - Nintendo Switch.lpl"}]})json")
                .arg(switchRom)
                .toUtf8());
  const QString cemuRoot = directory.path() + QStringLiteral("/cemu");
  createCemuFixture(cemuRoot, directory.path() + QStringLiteral("/wiiu"));

  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  RetroArchGameModel roms(database);
  roms.refreshFromRoots({root});
  QCOMPARE(roms.rowCount(), 3);
  CemuGameModel cemu(database);
  cemu.refreshFromRoots({cemuRoot});
  QCOMPARE(cemu.rowCount(), 1);

  ConsolePortalModel portals;
  portals.addRomModel(&roms);
  QCOMPARE(portals.rowCount(), 3);

  UnifiedGameModel games;
  games.addSourceModel(&roms);
  games.addSourceModel(&cemu);
  games.addSourceModel(&portals);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setConsolePortalsEnabled(true);
  QCOMPARE(library.rowCount(), 4);
  QStringList titles;
  int portalCount = 0;
  for (int row = 0; row < library.rowCount(); ++row) {
    const QVariantMap game = library.get(row);
    titles.append(game.value(QStringLiteral("title")).toString());
    if (game.value(QStringLiteral("isPortal")).toBool()) {
      ++portalCount;
    }
  }
  QCOMPARE(portalCount, 3);
  QVERIFY(titles.contains(QStringLiteral("Nintendo Switch")));
  QVERIFY(titles.contains(QStringLiteral("Super Mario 3D World")));
  QVERIFY(!titles.contains(QStringLiteral("Chrono Trigger")));

  library.setConsoleFilter(QStringLiteral("snes"));
  QCOMPARE(library.rowCount(), 1);
  QCOMPARE(library.get(0).value(QStringLiteral("title")).toString(),
           QStringLiteral("Chrono Trigger"));
  QVERIFY(!library.get(0).value(QStringLiteral("isPortal")).toBool());

  library.setConsoleFilter({});
  library.setConsolePortalsEnabled(false);
  QCOMPARE(library.rowCount(), 4);
  for (int row = 0; row < library.rowCount(); ++row) {
    QVERIFY(!library.get(row).value(QStringLiteral("isPortal")).toBool());
  }
}

void CoreTests::consolePortalsDoNotRebuildTheLibraryWhenCoversChange() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  const QString snes = directory.path() + QStringLiteral("/roms/Chrono Trigger.sfc");
  writeFile(snes, "sfc");
  writeFile(root + QStringLiteral("/retroarch.cfg"),
            QStringLiteral("playlist_directory = \"%1/playlists\"\n").arg(root).toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - SNES.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Chrono Trigger","db_name":"Nintendo - SNES.lpl"}]})json")
                .arg(snes)
                .toUtf8());

  RetroArchGameModel roms(directory.path() + QStringLiteral("/omakade.sqlite3"));
  roms.refreshFromRoots({root});
  QCOMPARE(roms.rowCount(), 1);

  ConsolePortalModel portals;
  portals.addRomModel(&roms);
  UnifiedGameModel games;
  games.addSourceModel(&roms);
  games.addSourceModel(&portals);
  LibraryFilterModel library;
  library.setSourceModel(&games);
  library.setConsolePortalsEnabled(true);
  library.setConsoleFilter(QStringLiteral("snes"));
  QCOMPARE(library.rowCount(), 1);

  QSignalSpy portalResets(&portals, &QAbstractItemModel::modelReset);
  QSignalSpy libraryResets(&library, &QAbstractItemModel::modelReset);
  roms.toggleFavorite(0);
  QCOMPARE(portalResets.count(), 0);
  QCOMPARE(libraryResets.count(), 0);
  QCOMPARE(library.rowCount(), 1);

  // Startup rescans of unchanged ROMs must not invalidate the whole grid.
  QSignalSpy portalChanges(&portals, &QAbstractItemModel::dataChanged);
  QSignalSpy libraryLayouts(&library, &QAbstractItemModel::layoutChanged);
  for (int scan = 0; scan < 3; ++scan) roms.refreshFromRoots({root});
  QCOMPARE(portalChanges.count(), 0);
  QCOMPARE(libraryLayouts.count(), 0);
  QCOMPARE(libraryResets.count(), 0);
}

void CoreTests::consolePortalsDoNotMergeDifferentFiles() {
  QCOMPARE(ConsoleCatalog::idFor(QStringLiteral("Nintendo - SNES")), QStringLiteral("snes"));
  QCOMPARE(ConsoleCatalog::displayNameFor(QStringLiteral("snes")),
           QStringLiteral("Super Nintendo"));
  QVERIFY(ConsoleCatalog::isDedicatedSource(QStringLiteral("Sony - PlayStation 2")));
  QVERIFY(ConsoleCatalog::isDedicatedSource(QStringLiteral("Nintendo Switch")));
  QVERIFY(ConsoleCatalog::isDedicatedSource(QStringLiteral("Wii U")));
  QVERIFY(!ConsoleCatalog::isDedicatedSource(QStringLiteral("Nintendo - SNES")));
  QCOMPARE(ConsoleCatalog::idFor(QStringLiteral("Xbox 360")), QStringLiteral("xbox360"));
  QCOMPARE(ConsoleCatalog::displayNameFor(QStringLiteral("xbox360")), QStringLiteral("Xbox 360"));
  QVERIFY(ConsoleCatalog::isDedicatedSource(QStringLiteral("Xbox 360")));
}

void CoreTests::romFoldersMergeWithPlaylistsByCanonicalPath() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString rom = directory.path() + QStringLiteral("/roms/snes/Chrono Trigger (USA).sfc");
  const QString sidecar = directory.path() + QStringLiteral("/roms/snes/Chrono Trigger (USA).png");
  writeFile(rom, "sfc");
  writeFile(sidecar, "art");
  const QString root = directory.path() + QStringLiteral("/retroarch");
  writeFile(root + QStringLiteral("/retroarch.cfg"),
            QStringLiteral("playlist_directory = \"%1/playlists\"\n").arg(root).toUtf8());
  writeFile(root + QStringLiteral("/playlists/Nintendo - SNES.lpl"),
            QStringLiteral(R"json({"version":"1.5","items":[{"path":"%1","label":"Chrono Trigger","core_path":"/cores/snes9x_libretro.so","db_name":"Nintendo - SNES.lpl"}]})json")
                .arg(rom)
                .toUtf8());

  RetroArchGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromSources({root}, {RomFolderScanner::encode(
                                       directory.path() + QStringLiteral("/roms/snes"),
                                       QStringLiteral("snes"))});
  QCOMPARE(model.rowCount(), 1);
  QCOMPARE(model.data(model.index(0), GameRoles::Title).toString(),
           QStringLiteral("Chrono Trigger"));
  QCOMPARE(model.data(model.index(0), GameRoles::LaunchTarget).toString(),
           QStringLiteral("/cores/snes9x_libretro.so"));
  QVERIFY(model.data(model.index(0), GameRoles::CoverPath).toString().contains(
      QStringLiteral("Chrono Trigger (USA).png")));
}

void CoreTests::romFoldersKeepSeparateCopies() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString play = directory.path() + QStringLiteral("/play/Mario.sfc");
  const QString backup = directory.path() + QStringLiteral("/backup/Mario.sfc");
  writeFile(play, "play");
  writeFile(backup, "backup");
  RetroArchGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromSources(
      {}, {RomFolderScanner::encode(directory.path() + QStringLiteral("/play"),
                                    QStringLiteral("snes")),
           RomFolderScanner::encode(directory.path() + QStringLiteral("/backup"),
                                    QStringLiteral("snes"))});
  QCOMPARE(model.rowCount(), 2);
}

void CoreTests::rommCatalogMapsOnlySupportedConfinedLocalFiles() {
  QTemporaryDir library;
  QTemporaryDir outside;
  QVERIFY(library.isValid());
  QVERIFY(outside.isValid());
  const QString gba = library.path() + QStringLiteral("/gba/roms/Advance Wars.gba");
  const QString switchGame = library.path() + QStringLiteral("/switch/roms/Astral/base.nsp");
  const QString outsideGame = outside.path() + QStringLiteral("/escape.gba");
  writeFile(gba, "gba");
  writeFile(switchGame, "nsp");
  writeFile(outsideGame, "outside");
  QVERIFY(QDir().mkpath(library.path() + QStringLiteral("/gba/roms")));
  QVERIFY(QFile::link(outsideGame, library.path() + QStringLiteral("/gba/roms/link.gba")));

  const QJsonArray items{
      QJsonObject{{"id", 1}, {"platform_slug", "gba"}, {"name", "Advance Wars"},
                  {"summary", "Turn-based strategy"}, {"fs_path", "gba/roms"},
                  {"fs_name", "Advance Wars.gba"}, {"path_cover_small", "/assets/cover/1.png"}},
      QJsonObject{{"id", 2}, {"platform_slug", "switch"}, {"name", "Astral Chain"},
                  {"fs_path", "switch/roms"}, {"fs_name", "Astral"},
                  {"files", QJsonArray{
                      QJsonObject{{"file_name", "update.nsp"},
                                  {"file_path", "switch/roms/Astral"},
                                  {"category", "update"}},
                      QJsonObject{{"file_name", "base.nsp"},
                                  {"file_path", "switch/roms/Astral"},
                                  {"category", "game"}}}}},
      QJsonObject{{"id", 3}, {"platform_slug", "gba"}, {"name", "Traversal"},
                  {"fs_path", "../outside"}, {"fs_name", "escape.gba"}},
      QJsonObject{{"id", 4}, {"platform_slug", "new-nintendo-3ds"}, {"name", "Unsupported"},
                  {"fs_path", "3ds/roms"}, {"fs_name", "game.3ds"}},
      QJsonObject{{"id", 5}, {"platform_slug", "gba"}, {"name", "Redirected"},
                  {"fs_path", "gba/roms"}, {"fs_name", "link.gba"}},
      QJsonObject{{"id", 1}, {"platform_slug", "gba"}, {"name", "Duplicate"},
                  {"fs_path", "gba/roms"}, {"fs_name", "Advance Wars.gba"}}};
  const QByteArray payload =
      QJsonDocument(QJsonObject{{"items", items}, {"offset", 0}, {"limit", 100}, {"total", 8}})
          .toJson(QJsonDocument::Compact);
  const RommScanResult result = RommScanner::parsePage(payload, library.path());
  QVERIFY(result.complete);
  QCOMPARE(result.games.size(), 2);
  QCOMPARE(result.games[0].appId, QStringLiteral("1"));
  QCOMPARE(result.games[0].contentPath, QFileInfo(gba).canonicalFilePath());
  QCOMPARE(result.games[0].system, QStringLiteral("gba"));
  QCOMPARE(result.games[0].coverReference, QStringLiteral("/assets/cover/1.png"));
  QCOMPARE(result.games[1].contentPath, QFileInfo(switchGame).canonicalFilePath());
  QCOMPARE(result.games[1].system, QStringLiteral("switch"));
  QCOMPARE(result.nextOffset, 6);
  QVERIFY(result.hasMore);
  QCOMPARE(result.warnings.size(), 1);
}

void CoreTests::malformedRommCatalogIsRejected() {
  QTemporaryDir library;
  QVERIFY(library.isValid());
  for (const QByteArray& payload :
       {QByteArray{}, QByteArray{"{"}, QByteArray{"[]"}, QByteArray{R"({"items":"not-an-array"})"},
        QByteArray{R"({"items":[],"offset":0,"total":5})"},
        QByteArray{R"({"items":[],"offset":2147483647})"},
        QByteArray{R"({"items":[],"offset":-1})"}, QByteArray{R"({"items":[],"limit":0})"},
        QByteArray{R"({"items":[],"total":"5"})"}, QByteArray{R"({"items":[],"total":1.5})"}}) {
    const RommScanResult result = RommScanner::parsePage(payload, library.path());
    QVERIFY(!result.complete);
    QVERIFY(result.games.isEmpty());
    QVERIFY(!result.warnings.isEmpty());
  }
  const auto empty = RommScanner::parsePage(R"({"items":[],"total":0})", library.path());
  QVERIFY(empty.complete);
  QVERIFY(!empty.hasMore);
  const auto end = RommScanner::parsePage(R"({"items":[],"offset":100})", library.path());
  QVERIFY(end.complete);
  QVERIFY(!end.hasMore);
  QCOMPARE(end.nextOffset, 100);
}

void CoreTests::cartridgeLaunchResolverPrefersPlaylistCoreThenStandalone() {
  const QString rom = QStringLiteral("/roms/Chrono Trigger.sfc");
  const LaunchCommand playlist = GameLauncher::resolvedCartridgeCommand(
      rom, QStringLiteral("/cores/snes9x_libretro.so"), false, true, QStringLiteral("snes9x"),
      QStringLiteral("/usr/lib/libretro/snes9x_libretro.so"));
  QCOMPARE(playlist.program, QStringLiteral("retroarch"));
  QCOMPARE(playlist.arguments,
           QStringList({QStringLiteral("--fullscreen"), QStringLiteral("-L"),
                        QStringLiteral("/cores/snes9x_libretro.so"), rom}));

  const LaunchCommand standalone = GameLauncher::resolvedCartridgeCommand(
      rom, {}, false, true, QStringLiteral("snes9x"),
      QStringLiteral("/usr/lib/libretro/snes9x_libretro.so"));
  QCOMPARE(standalone.program, QStringLiteral("snes9x"));
  QCOMPARE(standalone.arguments, QStringList({rom}));

  const LaunchCommand mapped = GameLauncher::resolvedCartridgeCommand(
      rom, {}, false, false, QStringLiteral("snes9x"),
      QStringLiteral("/usr/lib/libretro/snes9x_libretro.so"));
  QCOMPARE(mapped.program, QStringLiteral("retroarch"));
  QCOMPARE(mapped.arguments,
           QStringList({QStringLiteral("--fullscreen"), QStringLiteral("-L"),
                        QStringLiteral("/usr/lib/libretro/snes9x_libretro.so"), rom}));

  const LaunchCommand fallback = GameLauncher::resolvedCartridgeCommand(
      rom, {}, false, false, QStringLiteral("snes9x"), {});
  QCOMPARE(fallback.program, QStringLiteral("snes9x"));
  QVERIFY(!GameLauncher::resolvedCartridgeCommand(rom, {}, false, false, {}, {}).isValid());
}

void CoreTests::libretroCoverUrlsAndCachePathsAreStable() {
  QCOMPARE(RetroArchGameModel::libretroCoverUrl(
               QStringLiteral("Nintendo - Super Nintendo Entertainment System"),
               QStringLiteral("Chrono Trigger")),
           QStringLiteral("https://thumbnails.libretro.com/"
                          "Nintendo%20-%20Super%20Nintendo%20Entertainment%20System/"
                          "Named_Boxarts/Chrono%20Trigger.png"));
  const QString gameId = QStringLiteral("abc123");
  const QString cached = RetroArchGameModel::libretroCoverCachePath(gameId);
  QVERIFY(cached.endsWith(QStringLiteral("/omakade/covers/libretro/abc123.png")));
  QVERIFY(RetroArchGameModel::libretroCoverCachePath(QStringLiteral("../x")).isEmpty());
  const QStringList naLabels = RetroArchGameModel::coverLabelCandidates(
      QStringLiteral("Aladdin (NA)"), QStringLiteral("Aladdin (NA)"));
  QCOMPARE(naLabels.constFirst(), QStringLiteral("Aladdin (USA)"));
  QVERIFY(naLabels.contains(QStringLiteral("Aladdin (NA)")));
  QVERIFY(naLabels.contains(QStringLiteral("Aladdin")));
  const QStringList jpLabels = RetroArchGameModel::coverLabelCandidates(
      QStringLiteral("Chrono Trigger (JP)"), QStringLiteral("Chrono Trigger (Japan)"));
  QVERIFY(jpLabels.contains(QStringLiteral("Chrono Trigger (Japan)")));
  const auto translated = RetroArchGameModel::coverLabelCandidates(
      "Aretha (English Translated by Dynamic Designs)", "Aretha (English Translated by Dynamic Designs)");
  QVERIFY(translated.contains("Aretha (Japan)"));
  const auto revision = RetroArchGameModel::coverLabelCandidates("Battle Tycoon (JP, Rev 1)", "Battle Tycoon (JP, Rev 1)");
  QCOMPARE(revision.first(), QString("Battle Tycoon (Japan)"));
  QVERIFY(!translated.contains("Aretha II (Japan)"));


  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString rom = directory.path() + QStringLiteral("/Chrono Trigger.sfc");
  const QString sidecar = directory.path() + QStringLiteral("/Chrono Trigger.png");
  writeFile(rom, "sfc");
  writeFile(sidecar, "art");
  RetroArchGameModel model(directory.path() + QStringLiteral("/omakade.sqlite3"));
  model.refreshFromSources(
      {}, {RomFolderScanner::encode(directory.path(), QStringLiteral("snes"))});
  int row = -1;
  for (int index = 0; index < model.rowCount(); ++index) {
    if (model.data(model.index(index), GameRoles::Title).toString() ==
        QStringLiteral("Chrono Trigger")) {
      row = index;
      break;
    }
  }
  QVERIFY(row >= 0);
  const QString appId = model.data(model.index(row), GameRoles::AppId).toString();
  const QString before = model.data(model.index(row), GameRoles::CoverPath).toString();
  QVERIFY(before.contains(QStringLiteral("Chrono Trigger.png")));
  model.requestCover(appId);
  QCOMPARE(model.data(model.index(row), GameRoles::CoverPath).toString(), before);
}

void CoreTests::downloadedCoversSurviveARescan() {
  // RetroArch reports only the thumbnails installed in its own directory. A library without the
  // thumbnail packs reports none, and the scan used to write that emptiness over the covers
  // Omakade had downloaded from libretro, on every launch. A whole cache of artwork was thrown
  // away and re-fetched one visible card at a time, so a library showed a handful of covers
  // however many had already been downloaded.
  QStandardPaths::setTestModeEnabled(true);
  const auto restoreCache = qScopeGuard([] { QStandardPaths::setTestModeEnabled(false); });
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString root = directory.path() + QStringLiteral("/retroarch");
  const QString database = directory.path() + QStringLiteral("/omakade.sqlite3");
  createRetroArchFixture(root);

  const auto rowFor = [](const RetroArchGameModel& model, const QString& title) {
    for (int index = 0; index < model.rowCount(); ++index)
      if (model.data(model.index(index), GameRoles::Title).toString() == title)
        return index;
    return -1;
  };

  RetroArchGameModel model(database);
  model.refreshFromRoots({root});
  const int scanned = rowFor(model, QStringLiteral("Sonic & Tails"));
  const int downloaded = rowFor(model, QStringLiteral("Unassigned"));
  QVERIFY(scanned >= 0);
  QVERIFY(downloaded >= 0);
  // The fixture ships a thumbnail for one game and none for the other, which is the shape of a
  // real library: RetroArch knows about some of them and Omakade downloaded the rest.
  QVERIFY(model.data(model.index(scanned), GameRoles::CoverPath)
              .toString()
              .contains(QStringLiteral("Named_Boxarts")));
  QVERIFY(model.data(model.index(downloaded), GameRoles::CoverPath).toString().isEmpty());

  // Stand in for a cover arriving from libretro and being written by flushCoverWrites.
  const QString cached = directory.path() + QStringLiteral("/covers/libretro/downloaded.png");
  writeFile(cached, "cover");
  const QString appId = model.data(model.index(downloaded), GameRoles::AppId).toString();
  {
    QSqlDatabase writer =
        QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("cover-write-test"));
    writer.setDatabaseName(database);
    QVERIFY(writer.open());
    QSqlQuery update(writer);
    update.prepare(QStringLiteral("UPDATE retroarch_games SET cover_path = ? WHERE game_id = ?"));
    update.addBindValue(cached);
    update.addBindValue(appId);
    QVERIFY2(update.exec(), qPrintable(update.lastError().text()));
    writer.close();
  }
  QSqlDatabase::removeDatabase(QStringLiteral("cover-write-test"));

  model.refreshFromRoots({root});
  QCOMPARE(rowFor(model, QStringLiteral("Unassigned")), downloaded);
  QVERIFY(model.data(model.index(downloaded), GameRoles::CoverPath)
              .toString()
              .contains(QStringLiteral("downloaded.png")));
  // The scan still wins wherever it actually found artwork, so a thumbnail pack installed later
  // takes over from a downloaded cover rather than being ignored.
  QVERIFY(model.data(model.index(scanned), GameRoles::CoverPath)
              .toString()
              .contains(QStringLiteral("Named_Boxarts")));

  // And it has to survive a restart, which is where the loss showed: the scan runs 600ms after
  // the window opens, so every launch discarded what the last one had downloaded.
  RetroArchGameModel reloaded(database);
  reloaded.refreshFromRoots({root});
  const int reloadedRow = rowFor(reloaded, QStringLiteral("Unassigned"));
  QVERIFY(reloadedRow >= 0);
  QVERIFY(reloaded.data(reloaded.index(reloadedRow), GameRoles::CoverPath)
              .toString()
              .contains(QStringLiteral("downloaded.png")));

  // A missing file must be exposed as missing artwork so the view requests it again.
  QVERIFY(QFile::remove(cached));
  RetroArchGameModel missing(database);
  const int missingRow = rowFor(missing, QStringLiteral("Unassigned"));
  QVERIFY(missingRow >= 0);
  QVERIFY(missing.data(missing.index(missingRow), GameRoles::CoverPath).toString().isEmpty());

  // A library that has already lost its cover paths still has the files. Rather than making
  // someone scroll a thousand cartridges past the screen to download them a second time, the
  // covers already in the cache are taken back the next time the library is read.
  const QString cachePath = RetroArchGameModel::libretroCoverCachePath(appId);
  QVERIFY(!cachePath.isEmpty());
  writeFile(cachePath, "cover");
  const auto removeCached = qScopeGuard([cachePath] { QFile::remove(cachePath); });
  {
    QSqlDatabase writer =
        QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("cover-clear-test"));
    writer.setDatabaseName(database);
    QVERIFY(writer.open());
    QSqlQuery clear(writer);
    QVERIFY2(clear.exec(QStringLiteral("UPDATE retroarch_games SET cover_path = ''")),
             qPrintable(clear.lastError().text()));
    writer.close();
  }
  QSqlDatabase::removeDatabase(QStringLiteral("cover-clear-test"));
  RetroArchGameModel adopting(database);
  const int adoptedRow = rowFor(adopting, QStringLiteral("Unassigned"));
  QVERIFY(adoptedRow >= 0);
  QCOMPARE(adopting.data(adopting.index(adoptedRow), GameRoles::CoverPath).toString(),
           QUrl::fromLocalFile(cachePath).toString());
}

void CoreTests::gridMatchPrefersTheClosestYearAndRefusesTies() {
  // IGDB and SteamGridDB disagree about release years constantly for older games, because one
  // is dating the arcade original or the Japanese release and the other the cartridge that was
  // dumped. Requiring them to agree threw away covers the catalogue plainly had: Contra, T2 and
  // Aero the Acro-Bat 2 all have exactly one entry, off by a year or two.
  const QVariantList contra{
      QVariantMap{{"id", 36467}, {"title", "Contra"}, {"year", 1987}},
      QVariantMap{{"id", 36899}, {"title", "Contra III: The Alien Wars"}, {"year", 1992}}};
  QCOMPARE(GameMetadata::chooseGridMatch(contra, QStringLiteral("Contra"), 1988), qint64(36467));

  // The year is a tie-breaker, not a gate, so the closest of several is taken.
  const QVariantList gladiators{
      QVariantMap{{"id", 11}, {"title", "American Gladiators"}, {"year", 1993}},
      QVariantMap{{"id", 22}, {"title", "American Gladiators"}, {"year", 1991}}};
  QCOMPARE(GameMetadata::chooseGridMatch(gladiators, QStringLiteral("American Gladiators"), 1992),
           qint64(0));
  QCOMPARE(GameMetadata::chooseGridMatch(gladiators, QStringLiteral("American Gladiators"), 1991),
           qint64(22));

  // Two entries the same distance away are two different games with one name. Guessing between
  // them puts the wrong cover on the card, so neither is taken.
  const QVariantList paperboy{QVariantMap{{"id", 1}, {"title", "Paperboy"}, {"year", 1987}},
                              QVariantMap{{"id", 2}, {"title", "Paperboy"}, {"year", 1989}}};
  QCOMPARE(GameMetadata::chooseGridMatch(paperboy, QStringLiteral("Paperboy"), 1988), qint64(0));

  // A year missing on either side is not evidence against a match, only the absence of evidence
  // for one: it ranks behind an exact year and ahead of one that disagrees.
  const QVariantList keeper{QVariantMap{{"id", 5}, {"title", "Keeper"}, {"year", 0}},
                            QVariantMap{{"id", 6}, {"title", "Keeper"}, {"year", 1993}}};
  QCOMPARE(GameMetadata::chooseGridMatch(keeper, QStringLiteral("Keeper"), 1993), qint64(6));
  QCOMPARE(GameMetadata::chooseGridMatch({QVariantMap{{"id", 5}, {"title", "Keeper"}, {"year", 0}}},
                                         QStringLiteral("Keeper"), 1993),
           qint64(5));

  // Far enough apart and it is a different game that happens to share a name.
  const QVariantList tinStar{QVariantMap{{"id", 9}, {"title", "Tin Star"}, {"year", 2014}}};
  QCOMPARE(GameMetadata::chooseGridMatch(tinStar, QStringLiteral("Tin Star"), 1994), qint64(0));

  // The title still has to match exactly. Accepting a subtitle would turn The Lion King into
  // The Lion King III: Timon & Pumbaa, a different game with different artwork.
  const QVariantList lionKing{
      QVariantMap{{"id", 3}, {"title", "The Lion King III: Timon & Pumbaa"}, {"year", 1995}}};
  QCOMPARE(GameMetadata::chooseGridMatch(lionKing, QStringLiteral("The Lion King"), 1994),
           qint64(0));
  // Leading articles and accents are still spelling differences rather than different games.
  QCOMPARE(GameMetadata::chooseGridMatch(
               {QVariantMap{{"id", 4}, {"title", "Pokémon Stadium 2"}, {"year", 2000}}},
               QStringLiteral("Pokemon Stadium 2"), 2000),
           qint64(4));

  // The reported SNES cover exists under the macron spelling in SteamGridDB.
  const QString mickey = QStringLiteral("Mickey no Tokyo Disneyland Daibouken");
  const QString macron = QStringLiteral("Mickey no Tokyo Disneyland Daibōken");
  const QVariantMap mickeyGrid{{"id", 5342779}, {"title", macron}, {"year", 1994}};
  QCOMPARE(GameMetadata::chooseGridMatch({mickeyGrid}, mickey, 1994), qint64(5342779));
  QCOMPARE(GameMetadata::chooseGridMatch(
               {QVariantMap{{"id", 1}, {"title", mickey}, {"year", 1994}}}, macron, 1994),
           qint64(1));
  QCOMPARE(GameMetadata::chooseGridMatch(
               {QVariantMap{{"id", 1}, {"title", macron + " 2"}, {"year", 1994}}}, mickey, 1994),
           qint64(0));
  QCOMPARE(GameMetadata::chooseGridMatch(
               {mickeyGrid, QVariantMap{{"id", 2}, {"title", macron}, {"year", 1994}}},
               mickey, 1994), qint64(0));
  QCOMPARE(GameMetadata::chooseGridMatch(
               {QVariantMap{{"id", 1}, {"title", "Tokyo"}, {"year", 1994}}}, "Toukyou", 1994),
           qint64(0));

  const QVariantList alien{
      QVariantMap{{"id", 1235}, {"title", "Aliens vs. Predator"}, {"year", 2010}},
      QVariantMap{{"id", 36110}, {"title", "Alien vs. Predator: The Last of His Clan"}, {"year", 1993}},
      QVariantMap{{"id", 36481}, {"title", "Alien vs. Predator (Nintendo)"}, {"year", 1993}},
      QVariantMap{{"id", 5340703}, {"title", "Alien vs. Predator (Atari)"}, {"year", 1994}},
      QVariantMap{{"id", 5419537}, {"title", "Alien vs. Predator (Capcom)"}, {"year", 1994}}};
  QCOMPARE(GameMetadata::chooseGridMatch(alien, "Alien vs. Predator", 1993, "snes"), qint64(36481));
  QCOMPARE(GameMetadata::chooseGridMatch(alien, "Alien vs. Predator", 1993), qint64(0));
  QCOMPARE(GameMetadata::chooseGridMatch(alien, "Alien vs. Predator", 1993, "psx"), qint64(0));
  auto competingAlien = alien;
  competingAlien.append(QVariantMap{{"id", 99}, {"title", "Alien vs. Predator (SNES)"}, {"year", 1993}});
  QCOMPARE(GameMetadata::chooseGridMatch(competingAlien, "Alien vs. Predator", 1993, "snes"), qint64(0));

  // IGDB catalogues a licensed game under its publisher: a cartridge labelled Goof Troop is
  // "Disney's Goof Troop". SteamGridDB files it as plain Goof Troop, so searching and matching
  // on the name as written returned ten other Disney games and not that one.
  QCOMPARE(GameMetadata::withoutBrandPrefix(QStringLiteral("disney s goof troop")),
           QStringLiteral("goof troop"));
  QCOMPARE(GameMetadata::withoutBrandPrefix(QStringLiteral("goof troop")),
           QStringLiteral("goof troop"));
  const QVariantList goofTroop{
      QVariantMap{{"id", 38379}, {"title", "Goof Troop"}, {"year", 1993}},
      QVariantMap{{"id", 1657}, {"title", "Disney's Darkwing Duck"}, {"year", 1992}}};
  QCOMPARE(GameMetadata::chooseGridMatch(goofTroop, QStringLiteral("Disney's Goof Troop"), 1993),
           qint64(38379));

  // The prefix is only ignored once the name as written has found nothing. Otherwise Kirby's
  // Dream Land would be free to become any game called Dream Land while the real one sits in
  // the same set of results.
  const QVariantList kirby{
      QVariantMap{{"id", 100}, {"title", "Kirby's Dream Land"}, {"year", 1992}},
      QVariantMap{{"id", 200}, {"title", "Dream Land"}, {"year", 1992}}};
  QCOMPARE(GameMetadata::chooseGridMatch(kirby, QStringLiteral("Kirby's Dream Land"), 1992),
           qint64(100));
  // An ambiguous name is still refused rather than rescued by the looser pass.
  const QVariantList twoDreamLands{
      QVariantMap{{"id", 200}, {"title", "Dream Land"}, {"year", 1992}},
      QVariantMap{{"id", 201}, {"title", "Konami's Dream Land"}, {"year", 1992}}};
  QCOMPARE(GameMetadata::chooseGridMatch(twoDreamLands, QStringLiteral("Sega's Dream Land"), 1992),
           qint64(0));

  // A rules change has to reach libraries that have already been through a pass. Without this
  // every entry would wait out its backoff first, and the day the fix is made nothing changes.
  const qint64 now = 1788700000;
  QVariantMap fresh{{"coverRules", GameMetadata::kCoverRulesVersion}, {"coverAttempt", now - 60}};
  QVERIFY(!GameMetadata::needsCoverAttempt(fresh, now));
  QVariantMap olderRules{{"coverRules", GameMetadata::kCoverRulesVersion - 1},
                         {"coverAttempt", now - 60}};
  QVERIFY(GameMetadata::needsCoverAttempt(olderRules, now));
  QVERIFY(GameMetadata::needsCoverAttempt(QVariantMap{{"coverAttempt", now - 60}}, now));
  QVariantMap aged{{"coverRules", GameMetadata::kCoverRulesVersion},
                   {"coverAttempt", now - GameMetadata::kCoverAttemptBackoffSeconds - 1}};
  QVERIFY(GameMetadata::needsCoverAttempt(aged, now));
}

void CoreTests::cemuLauncherBuildsSafeCommands() {
  const LaunchCommand native =
      GameLauncher::cemuCommand(QStringLiteral("/games/mario.rpx"), false);
  QCOMPARE(native.program, QStringLiteral("cemu"));
  QCOMPARE(native.arguments, QStringList({QStringLiteral("--fullscreen"), QStringLiteral("-g"),
                                          QStringLiteral("/games/mario.rpx")}));
  const LaunchCommand flatpak =
      GameLauncher::cemuCommand(QStringLiteral("/games/mario.wua"), true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.at(1), QStringLiteral("info.cemu.Cemu"));
  QCOMPARE(flatpak.arguments.constLast(), QStringLiteral("/games/mario.wua"));
  QVERIFY(!GameLauncher::cemuCommand(QStringLiteral("bad;id"), false).isValid());
  QVERIFY(!GameLauncher::cemuCommand(QStringLiteral("/games/notes.txt"), false).isValid());
}

void CoreTests::melondsLauncherBuildsSafeCommands() {
  const LaunchCommand native =
      GameLauncher::melondsCommand(QStringLiteral("/games/homebrew.nds"), false);
  QCOMPARE(native.program, QStringLiteral("melonDS"));
  QCOMPARE(native.arguments, QStringList({QStringLiteral("/games/homebrew.nds")}));
  const LaunchCommand flatpak =
      GameLauncher::melondsCommand(QStringLiteral("/games/homebrew.srl"), true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.at(1), QStringLiteral("net.kuribo64.melonDS"));
  QCOMPARE(flatpak.arguments.constLast(), QStringLiteral("/games/homebrew.srl"));
  QVERIFY(!GameLauncher::melondsCommand(QStringLiteral("bad;id"), false).isValid());
  QVERIFY(!GameLauncher::melondsCommand(QStringLiteral("/games/notes.txt"), false).isValid());
}

void CoreTests::processMatcherExtractsRomPaths() {
  ProcessProfileSet profiles;
  profiles.emulators.append({.name = QStringLiteral("Ryujinx"),
                             .binaries = {QStringLiteral("Ryujinx")},
                             .rescanSource = QStringLiteral("Ryujinx")});
  profiles.emulators.append({.name = QStringLiteral("Eden"), .binaries = {QStringLiteral("eden")}});
  profiles.emulators.append({.name = QStringLiteral("Cemu"), .binaries = {QStringLiteral("cemu")}});
  profiles.romExtensions = {QStringLiteral("nsp"), QStringLiteral("sfc"), QStringLiteral("wua")};

  const QVector<ProcessSnapshot> processes = {
      {.pid = 10,
       .procStart = 100,
       .comm = QStringLiteral("Ryujinx"),
       .arguments = {QStringLiteral("/usr/bin/Ryujinx"),
                     QStringLiteral("/data/Games/Switch/Game.nsp")}},
      {.pid = 11,
       .procStart = 101,
       .comm = QStringLiteral("eden"),
       .arguments = {QStringLiteral("AppRun"), QStringLiteral("-g"),
                     QStringLiteral("/data/Games/Switch/FFT The Ivalice.nsp")}},
      {.pid = 12,
       .procStart = 102,
       .comm = QStringLiteral("RetroArch"),
       .arguments = {QStringLiteral("retroarch"), QStringLiteral("-L"),
                     QStringLiteral("/usr/lib/libretro/snes9x_libretro.so"),
                     QStringLiteral("/data/roms/snes/Game.sfc")}},
      {.pid = 13,
       .procStart = 103,
       .comm = QStringLiteral("rsync"),
       .arguments = {QStringLiteral("rsync"), QStringLiteral("/backup/Game.nsp")}},
      {.pid = 14,
       .procStart = 104,
       .comm = QStringLiteral("Ryujinx"),
       .arguments = {QStringLiteral("/usr/bin/Ryujinx")}},
      {.pid = 15,
       .procStart = 105,
       .comm = QStringLiteral("cemu"),
       .arguments = {QStringLiteral("cemu"), QStringLiteral("-g"),
                     QStringLiteral("/data/Games/Wii U/Game.wua")}}};
  const QVector<SessionMatch> matches = ProcessMatcher::match(processes, profiles);
  QCOMPARE(matches.size(), 3);
  QCOMPARE(matches.at(0).pid, qint64(10));
  QCOMPARE(matches.at(0).gamePath, QStringLiteral("/data/Games/Switch/Game.nsp"));
  QCOMPARE(matches.at(0).emulator, QStringLiteral("Ryujinx"));
  QCOMPARE(matches.at(0).rescanSource, QStringLiteral("Ryujinx"));
  QCOMPARE(matches.at(1).pid, qint64(11));
  QCOMPARE(matches.at(1).gamePath, QStringLiteral("/data/Games/Switch/FFT The Ivalice.nsp"));
  QCOMPARE(matches.at(1).emulator, QStringLiteral("Eden"));
  QVERIFY(matches.at(1).rescanSource.isEmpty());
  QCOMPARE(matches.at(2).pid, qint64(15));
  QCOMPARE(matches.at(2).gamePath, QStringLiteral("/data/Games/Wii U/Game.wua"));
  QCOMPARE(matches.at(2).emulator, QStringLiteral("Cemu"));
}

void CoreTests::windowTitlesAttributeFilePickerLoads() {
  // A game the emulator loaded from its own file picker names nothing on the
  // command line, so the window title is the only evidence available.
  ProcessProfileSet profiles;
  profiles.emulators.append({.name = QStringLiteral("PCSX2"),
                             .binaries = {QStringLiteral("pcsx2-qt")},
                             .rescanSource = QStringLiteral("PCSX2")});
  profiles.emulators.append({.name = QStringLiteral("Ryujinx"),
                             .binaries = {QStringLiteral("Ryujinx")}});
  profiles.romExtensions = {QStringLiteral("iso"), QStringLiteral("nsp")};

  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-title-index");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QSqlQuery query(database);
    // The caches the sources fill in. Only a title and a content path matter here.
    QVERIFY(query.exec("CREATE TABLE pcsx2_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                       "path TEXT NOT NULL, serial TEXT)"));
    QVERIFY(query.exec("INSERT INTO pcsx2_games VALUES('a','Dragon Quest VIII',"
                       "'/games/ps2/Dragon Quest VIII.iso','SLUS-1')"));
    QVERIFY(query.exec("INSERT INTO pcsx2_games VALUES('b','Shadow of the Colossus',"
                       "'/games/ps2/Shadow of the Colossus.iso','SLUS-2')"));
    QVERIFY(query.exec("INSERT INTO pcsx2_games VALUES('c','Okami',"
                       "'/games/ps2/Okami.iso','SLUS-3')"));
    QVERIFY(query.exec("CREATE TABLE ryujinx_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                       "path TEXT)"));
    QVERIFY(query.exec("INSERT INTO ryujinx_games VALUES('d','Mario Kart 8 Deluxe',"
                       "'/games/switch/Mario Kart 8 Deluxe.nsp')"));
    // Two different games sharing one title, and one game reachable under two
    // content paths. Both are ambiguous and must never be guessed at.
    QVERIFY(query.exec("INSERT INTO pcsx2_games VALUES('e','Silent Hill 2',"
                       "'/games/ps2/Silent Hill 2 (USA).iso','SLUS-4')"));
    QVERIFY(query.exec("INSERT INTO pcsx2_games VALUES('f','Silent Hill 2',"
                       "'/games/ps2/Silent Hill 2 (Europe).iso','SLES-1')"));
    QVERIFY(query.exec("CREATE TABLE dolphin_games (game_id TEXT PRIMARY KEY, "
                       "name TEXT NOT NULL, path TEXT)"));
    QVERIFY(query.exec("INSERT INTO dolphin_games VALUES('g','Mario Kart 8 Deluxe',"
                       "'/games/gamecube/Mario Kart 8 Deluxe.rvz')"));
    // A cache with the wrong shape is skipped, never guessed at.
    QVERIFY(query.exec("CREATE TABLE cemu_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL)"));
    QVERIFY(query.exec("CREATE TABLE cemu_graphic_packs (title TEXT, contents TEXT)"));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }

  SessionTitleIndex index;
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QVERIFY(index.refresh(database));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  QCOMPARE(index.size(), 7);

  // A title two different games share, or one a game carries under two content
  // paths, is ambiguous: attributing either would silently bill the wrong game.
  QVERIFY(index.pathForWindowTitle(QStringLiteral("Silent Hill 2"), QStringLiteral("PCSX2"))
              .isEmpty());
  QVERIFY(index
              .pathForWindowTitle(QStringLiteral("PCSX2 1.7.5 - Silent Hill 2"),
                                  QStringLiteral("PCSX2"))
              .isEmpty());
  // The same title across two emulators is ambiguous when no emulator is given,
  // and resolved once the caller says which emulator the process is.
  QVERIFY(index
              .pathForWindowTitle(QStringLiteral("Mario Kart 8 Deluxe"), QString{})
              .isEmpty());
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("Mario Kart 8 Deluxe"),
                                    QStringLiteral("Ryujinx")),
           QStringLiteral("/games/switch/Mario Kart 8 Deluxe.nsp"));
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("Mario Kart 8 Deluxe"),
                                    QStringLiteral("Dolphin")),
           QStringLiteral("/games/gamecube/Mario Kart 8 Deluxe.rvz"));

  // The decorated title a real emulator reports still names the game.
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("PCSX2 1.7.5 - Dragon Quest VIII"),
                                    QStringLiteral("PCSX2")),
           QStringLiteral("/games/ps2/Dragon Quest VIII.iso"));
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("Dragon Quest VIII [NTSC]"),
                                    QStringLiteral("PCSX2")),
           QStringLiteral("/games/ps2/Dragon Quest VIII.iso"));
  QCOMPARE(index.pathForWindowTitle(QStringLiteral("Ryujinx 1.1.0  |  Mario Kart 8 Deluxe"),
                                    QStringLiteral("Ryujinx")),
           QStringLiteral("/games/switch/Mario Kart 8 Deluxe.nsp"));
  // An emulator's own window (loading, settings) names no game.
  QVERIFY(index.pathForWindowTitle(QStringLiteral("PCSX2 1.7.5"), QStringLiteral("PCSX2"))
              .isEmpty());
  QVERIFY(index.pathForWindowTitle(QStringLiteral("Ryujinx Settings"), QStringLiteral("Ryujinx"))
              .isEmpty());
  // One emulator's cache never answers for another, and a known title does not
  // answer when the process belongs to an emulator with no such game.
  QVERIFY(index.pathForWindowTitle(QStringLiteral("PCSX2 1.7.5 - Dragon Quest VIII"),
                                   QStringLiteral("Ryujinx"))
              .isEmpty());
  // A name has to appear whole, so a longer word that merely starts the same is
  // not a match, even when the name is long enough to be matchable.
  QVERIFY(index
              .pathForWindowTitle(QStringLiteral("DragonQuest VIII Adventure"),
                                  QStringLiteral("PCSX2"))
              .isEmpty());
  // Two known games in one title is ambiguous, so it is refused rather than guessed.
  QVERIFY(index
              .pathForWindowTitle(
                  QStringLiteral("Dragon Quest VIII vs Shadow of the Colossus"),
                  QStringLiteral("PCSX2"))
              .isEmpty());
  QVERIFY(index.pathForWindowTitle(QStringLiteral("Dragon Quest VIII"),
                                   QStringLiteral("PCSX2"))
              .endsWith(QStringLiteral("Dragon Quest VIII.iso")));
  // A short name is too weak to match on, whatever the window says.
  QCOMPARE(SessionTitleIndex::normalize(QStringLiteral("Okami")), QStringLiteral("okami"));
  QVERIFY(SessionTitleIndex::normalize(QStringLiteral("Okami")).size() <
          SessionTitleIndex::kMinimumMatchLength);
  QVERIFY(index
              .pathForWindowTitle(QStringLiteral("Okami HD Remaster"), QStringLiteral("PCSX2"))
              .isEmpty());
  QCOMPARE(SessionTitleIndex::normalize(QStringLiteral("  Dragon Quest VIII [NTSC] (v1.0)  ")),
           QStringLiteral("dragon quest viii ntsc v1 0"));

  // The matcher attributes a title-only process, and keeps the two kinds of match
  // distinguishable so a title match is never treated as a verified process.
  const QVector<ProcessSnapshot> processes = {
      {.pid = 20,
       .procStart = 200,
       .comm = QStringLiteral("pcsx2-qt"),
       .arguments = {QStringLiteral("/usr/bin/pcsx2-qt")}},
      {.pid = 21,
       .procStart = 201,
       .comm = QStringLiteral("Ryujinx"),
       .arguments = {QStringLiteral("/usr/bin/Ryujinx"),
                     QStringLiteral("/games/switch/Another.nsp")}}};
  // Only the process that names its own game is matched without windows; the
  // file-picker load is invisible on the command line.
  QCOMPARE(ProcessMatcher::match(processes, profiles).size(), 1);
  const QVector<SessionMatch> titled = ProcessMatcher::matchWithWindowTitles(
      processes, profiles,
      [](qint64 pid) {
        return pid == 20 ? QStringLiteral("PCSX2 1.7.5 - Shadow of the Colossus")
                         : QStringLiteral("Ryujinx 1.1.0");
      },
      [&index](const QString& title, const QString& emulator) {
        return index.pathForWindowTitle(title, emulator);
      });
  // Only the process with no path of its own is attributed from a title, and the
  // one that named its own game is left alone.
  QCOMPARE(titled.size(), 2);
  const auto matchForPid = [&titled](qint64 pid) {
    for (const SessionMatch& match : titled) {
      if (match.pid == pid) return match;
    }
    return SessionMatch{};
  };
  const SessionMatch fromTitle = matchForPid(20);
  QCOMPARE(fromTitle.gamePath, QStringLiteral("/games/ps2/Shadow of the Colossus.iso"));
  QCOMPARE(fromTitle.emulator, QStringLiteral("PCSX2"));
  QVERIFY(ProcessMatcher::matchCameFromWindowTitle(fromTitle));
  QVERIFY(fromTitle.procStart <= 0);
  const SessionMatch fromPath = matchForPid(21);
  QCOMPARE(fromPath.gamePath, QStringLiteral("/games/switch/Another.nsp"));
  QVERIFY(!ProcessMatcher::matchCameFromWindowTitle(fromPath));
  // Without a resolver, or with windows unavailable, nothing new is attributed.
  QCOMPARE(ProcessMatcher::matchWithWindowTitles(processes, profiles, {}, {}).size(), 1);
  QCOMPARE(ProcessMatcher::matchWithWindowTitles(
               processes, profiles, [](qint64) { return QString{}; },
               [&index](const QString& title, const QString& emulator) {
                 return index.pathForWindowTitle(title, emulator);
               })
               .size(),
           1);
  // The compositor answer is read strictly; a malformed one attributes nothing.
  const QVector<HyprlandWindows::Window> windows = HyprlandWindows::parse(
      R"([{"address":"0x1","pid":20,"title":"PCSX2 1.7.5 - Okami"},)"
      R"({"address":"0x2","pid":99,"title":""},{"pid":0,"title":"no pid"}])");
  QCOMPARE(windows.size(), 1);
  QCOMPARE(HyprlandWindows::titleForPid(windows, 20), QStringLiteral("PCSX2 1.7.5 - Okami"));
  QVERIFY(HyprlandWindows::titleForPid(windows, 21).isEmpty());
  QString parseError;
  QVERIFY(HyprlandWindows::parse(QByteArray("not json"), &parseError).isEmpty());
  QVERIFY(!parseError.isEmpty());
  QVERIFY(HyprlandWindows::parse(QByteArray("{\"pid\":1}")).isEmpty());
  // Focus state comes from the compositor, so pause-on-unfocus can tell a game
  // that is on screen from one sitting behind other work.
  const QVector<HyprlandWindows::Window> focused = HyprlandWindows::parse(
      R"([{"address":"0x1","pid":30,"title":"PCSX2 1.7.5 - Okami","focusHistoryID":0},)"
      R"({"address":"0x2","pid":31,"title":"Other","focusHistoryID":1}])");
  QCOMPARE(focused.size(), 2);
  QVERIFY(!HyprlandWindows::isUnfocused(focused, 30));
  QVERIFY(HyprlandWindows::isUnfocused(focused, 31));
  // A pid that owns no window is not unfocused: it has simply not opened one yet,
  // and pausing it would stop billing a run that is still starting up.
  QVERIFY(!HyprlandWindows::isUnfocused(focused, 32));
  QVERIFY(!HyprlandWindows::isUnfocused({}, 30));
  QVERIFY(!HyprlandWindows::isUnfocused(focused, 0));
  // A compositor that stops reporting focus history pauses nothing, because an
  // unknown id is not read as "unfocused".
  const QVector<HyprlandWindows::Window> unknown =
      HyprlandWindows::parse(R"([{"pid":30,"title":"PCSX2 1.7.5 - Okami"}])");
  QCOMPARE(unknown.size(), 1);
  QVERIFY(!HyprlandWindows::isUnfocused(unknown, 30));
  // The real profile file and the real cache vocabulary have to agree. A profile
  // can name binaries Omakade has no source for, and when that emulator's games
  // live in another source's cache, the profile has to be told so, or the
  // window-title path attributes nothing for it and the feature is dead exactly
  // where it was meant to work. Profiles for emulators Omakade has no source for
  // yet are expected to resolve to nothing and are listed as such.
  {
    QString profileError;
    const ProcessProfileSet shipped = ProcessMatcher::load(
        QStringLiteral(OMAKADE_FIXTURE_DIR "/../../resources/sessiond-profiles.json"),
        &profileError);
    QVERIFY2(profileError.isEmpty(), qPrintable(profileError));
    SessionTitleIndex shippedIndex;
    {
      QSqlDatabase database;
      QVERIFY(SessionDatabase::open(database, path, connection));
      QVERIFY(shippedIndex.refresh(database));
      database.close();
      database = {};
      QSqlDatabase::removeDatabase(connection);
    }
    // Profiles whose games this fixture's caches hold. Dolphin is in it because a
    // second cache row carries the same title, which is exactly the cross-emulator
    // ambiguity the index resolves per emulator.
    const QStringList expected = {QStringLiteral("Ryujinx"), QStringLiteral("Eden"),
                                  QStringLiteral("Dolphin")};
    for (const SessionProcessProfile& profile : shipped.emulators) {
      const QVector<ProcessSnapshot> probe = {{.pid = 60,
                                               .procStart = 600,
                                               .comm = profile.binaries.first(),
                                               .arguments = {QStringLiteral("/usr/bin/") +
                                                             profile.binaries.first()}}};
      const QVector<SessionMatch> matched = ProcessMatcher::matchWithWindowTitles(
          probe, shipped,
          [](qint64) { return QStringLiteral("Mario Kart 8 Deluxe"); },
          [&shippedIndex](const QString& title, const QString& emulator) {
            return shippedIndex.pathForWindowTitle(title, emulator);
          });
      const bool wantMatch = expected.contains(profile.name);
      QVERIFY2(!matched.isEmpty() == wantMatch,
               qPrintable(QStringLiteral("profile %1 attributed %2, expected %3")
                              .arg(profile.name,
                                   matched.isEmpty() ? QStringLiteral("nothing")
                                                     : matched.first().gamePath,
                                   wantMatch ? QStringLiteral("a game")
                                             : QStringLiteral("nothing"))));
      if (!wantMatch) {
        continue;
      }
      // Each emulator resolves through its own cache: the Switch profiles through
      // Ryujinx's, Dolphin through its own, even though the title is the same.
      const QString wantPath = profile.name == QStringLiteral("Dolphin")
                                   ? QStringLiteral("/games/gamecube/Mario Kart 8 Deluxe.rvz")
                                   : QStringLiteral("/games/switch/Mario Kart 8 Deluxe.nsp");
      QCOMPARE(matched.first().gamePath, wantPath);
    }
  }
}

void CoreTests::attributionOutranksWindowTitles() {
  // Three kinds of evidence, strongest first: the command line, then the emulator's own record
  // of the game it is running, then the window title.
  ProcessProfileSet profiles;
  profiles.emulators.append({.name = QStringLiteral("Dolphin"),
                             .binaries = {QStringLiteral("dolphin-emu")},
                             .rescanSource = QStringLiteral("Dolphin")});
  profiles.romExtensions = {QStringLiteral("rvz")};
  const QVector<ProcessSnapshot> processes = {
      // Names its own game, so nothing weaker may be consulted about it.
      {.pid = 10,
       .procStart = 100,
       .comm = QStringLiteral("dolphin-emu"),
       .arguments = {QStringLiteral("/usr/bin/dolphin-emu"),
                     QStringLiteral("/games/gamecube/FromCommandLine.rvz")}},
      // Loaded from Dolphin's own file picker: no path, but its record proves the game.
      {.pid = 11,
       .procStart = 101,
       .comm = QStringLiteral("dolphin-emu"),
       .arguments = {QStringLiteral("/usr/bin/dolphin-emu")}},
      // No path and no record, so the window title is all that is left.
      {.pid = 12,
       .procStart = 102,
       .comm = QStringLiteral("dolphin-emu"),
       .arguments = {QStringLiteral("/usr/bin/dolphin-emu")}}};
  QVector<qint64> askedAttribution;
  QVector<qint64> askedTitles;
  const QVector<SessionMatch> matches = ProcessMatcher::matchWithAttribution(
      processes, profiles,
      [&askedTitles](qint64 pid) {
        askedTitles.append(pid);
        return QStringLiteral("Dolphin 2606 - FromTheTitle");
      },
      [](const QString& title, const QString& emulator) -> QString {
        Q_UNUSED(emulator);
        return title.endsWith(QStringLiteral("FromTheTitle"))
                   ? QStringLiteral("/games/gamecube/FromTheTitle.rvz")
                   : QString{};
      },
      [&askedAttribution](qint64 pid, qint64 procStart, const QString& emulator) {
        askedAttribution.append(pid);
        if (emulator != QStringLiteral("Dolphin") || procStart != 101) {
          return AttributionAdapter::Result{};
        }
        // Deliberately a different game from the title, so the winner is unambiguous.
        return AttributionAdapter::Result{
            .gamePath = QStringLiteral("/games/gamecube/FromTheRecord.rvz"),
            .stale = false,
            .refused = false};
      });
  QCOMPARE(matches.size(), 3);
  const auto pathFor = [&matches](qint64 pid) {
    for (const SessionMatch& match : matches) {
      if (match.pid == pid) {
        return match.gamePath;
      }
    }
    return QString{};
  };
  QCOMPARE(pathFor(10), QStringLiteral("/games/gamecube/FromCommandLine.rvz"));
  QCOMPARE(pathFor(11), QStringLiteral("/games/gamecube/FromTheRecord.rvz"));
  QCOMPARE(pathFor(12), QStringLiteral("/games/gamecube/FromTheTitle.rvz"));
  // A process that named its own game is never offered to a weaker kind, and a process the
  // record attributed is never offered to a title.
  QVERIFY(!askedAttribution.contains(10));
  QVERIFY(askedAttribution.contains(11));
  QVERIFY(!askedTitles.contains(10));
  QVERIFY(!askedTitles.contains(11));
  QVERIFY(askedTitles.contains(12));
  // A record match keeps the verified process identity, so a session built from it ends with
  // the process rather than with a title that happens to stop resolving. A title match keeps
  // its negative start time, which is how the recorder tells the two apart.
  SessionMatch fromRecord;
  SessionMatch fromTitle;
  for (const SessionMatch& match : matches) {
    if (match.pid == 11) {
      fromRecord = match;
    }
    if (match.pid == 12) {
      fromTitle = match;
    }
  }
  QCOMPARE(fromRecord.procStart, 101);
  QVERIFY(!ProcessMatcher::matchCameFromWindowTitle(fromRecord));
  QCOMPARE(fromRecord.rescanSource, QStringLiteral("Dolphin"));
  QVERIFY(ProcessMatcher::matchCameFromWindowTitle(fromTitle));
  // Without an attribution resolver the pass still behaves exactly as it did: the record-only
  // process falls back to its title.
  const QVector<SessionMatch> withoutRecord = ProcessMatcher::matchWithAttribution(
      processes, profiles, [](qint64) { return QStringLiteral("Dolphin 2606 - FromTheTitle"); },
      [](const QString&, const QString&) { return QStringLiteral("/games/gamecube/FromTheTitle.rvz"); },
      ProcessMatcher::AttributionResolver{});
  QCOMPARE(withoutRecord.size(), 3);
  for (const SessionMatch& match : withoutRecord) {
    if (match.pid == 11) {
      QCOMPARE(match.gamePath, QStringLiteral("/games/gamecube/FromTheTitle.rvz"));
      QVERIFY(match.procStart <= 0);
    }
  }
}

void CoreTests::stoppedHeartbeatNeedsTheWindowToAgree() {
  // A Dolphin whose record stopped advancing is either paused or closed back to its own menu, and
  // the window is the only thing that tells them apart. Weak evidence never chooses a game here:
  // it can only withdraw one whose own evidence stopped, so a mismatch ends the session rather
  // than handing the play to whatever the window happens to name.
  const AttributionAdapter::Result stopped{
      .gamePath = QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"),
      .stale = true,
      .refused = false};
  // The window still names the game, so a paused game keeps billing.
  const AttributionAdapter::Result kept = AttributionAdapter::resolveStoppedHeartbeat(
      stopped, QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"));
  QCOMPARE(kept.gamePath, stopped.gamePath);
  QVERIFY(kept.stale);
  // The window no longer names it, which is what a game closed to the menu looks like.
  QVERIFY(!AttributionAdapter::resolveStoppedHeartbeat(stopped, QString()).attributed());
  // A window naming a different game does not hand this play to that game.
  QVERIFY(!AttributionAdapter::resolveStoppedHeartbeat(
               stopped, QStringLiteral("/games/gamecube/Another.rvz"))
               .attributed());
  // Fresh evidence is never second-guessed by a title.
  const AttributionAdapter::Result fresh{
      .gamePath = stopped.gamePath, .stale = false, .refused = false};
  QCOMPARE(AttributionAdapter::resolveStoppedHeartbeat(fresh, QString()).gamePath, fresh.gamePath);
  QCOMPARE(AttributionAdapter::resolveStoppedHeartbeat(fresh, QStringLiteral("/games/gamecube/x"))
               .gamePath,
           fresh.gamePath);
  // A result that never confirmed anything stays empty either way.
  QVERIFY(!AttributionAdapter::resolveStoppedHeartbeat({}, QString()).attributed());
  QVERIFY(!AttributionAdapter::resolveStoppedHeartbeat({}, stopped.gamePath).attributed());
}

void CoreTests::melondsScannerReadsDsHeadersAndRefusesNonGames() {
  // melonDS keeps no game library of its own, so a DS game is discovered from the folders the user
  // keeps ROMs in and named from the ROM header melonDS reads. Most of what follows is about what
  // must not be imported: the extension is not evidence that melonDS can open a file.
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const ConsoleDefinition* dsConsole = ConsoleCatalog::find(QStringLiteral("DS"));
  QVERIFY(dsConsole != nullptr);
  QCOMPARE(dsConsole->id, QStringLiteral("ds"));
  QCOMPARE(dsConsole->displayName, QStringLiteral("Nintendo DS"));
  QCOMPARE(dsConsole->extensions,
           QStringList({QStringLiteral("nds"), QStringLiteral("srl"), QStringLiteral("dsi"),
                        QStringLiteral("ids")}));
  QVERIFY(dsConsole->dedicatedSource);
  const QString folder = directory.filePath(QStringLiteral("DS"));
  QVERIFY(QDir().mkpath(folder));
  // A helper that reports failure by returning nothing, because QVERIFY cannot be used inside a
  // lambda that returns a value: it expands to a bare return.
  const auto writeRom = [&folder](const QString& name, const QByteArray& title,
                                  const QByteArray& gameCode, quint8 unitCode,
                                  quint32 arm9Offset, quint32 dsiTitleIdHigh) -> QString {
    QByteArray header(0x300, '\0');
    header.replace(0x000, title.size(), title);
    header.replace(0x00C, gameCode.size(), gameCode);
    header[0x012] = static_cast<char>(unitCode);
    const auto put = [&header](int offset, quint32 value) {
      for (int byte = 0; byte < 4; ++byte) {
        header[offset + byte] = static_cast<char>((value >> (8 * byte)) & 0xff);
      }
    };
    put(0x020, arm9Offset);
    put(0x234, dsiTitleIdHigh);
    const QString path = folder + QLatin1Char('/') + name;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      return {};
    }
    if (file.write(header) != static_cast<qint64>(header.size())) {
      return {};
    }
    file.close();
    return path;
  };
  const auto writeBytes = [&folder](const QString& name, const QByteArray& bytes) {
    QFile file(folder + QLatin1Char('/') + name);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      return false;
    }
    const bool written = file.write(bytes) == static_cast<qint64>(bytes.size());
    file.close();
    return written;
  };
  // A licensed DS dump, a DSi title, and a homebrew dump whose code region says so.
  const QString licensed = writeRom(QStringLiteral("Pokemon Platinum (USA).nds"),
                                    QByteArrayLiteral("POKEMON PL"), QByteArrayLiteral("IPKE"),
                                    0x00, 0x4000, 0);
  const QString dsi = writeRom(QStringLiteral("System Title.nds"), QByteArrayLiteral("DSiWARE"),
                               QByteArrayLiteral("K2SE"), 0x02, 0x4000, 0x00030004);
  const QString homebrew = writeRom(QStringLiteral("Homebrew Demo.nds"),
                                    QByteArrayLiteral("HOMEBREW"), QByteArrayLiteral("####"),
                                    0x00, 0x0200, 0);
  QVERIFY(!licensed.isEmpty());
  QVERIFY(!dsi.isEmpty());
  QVERIFY(!homebrew.isEmpty());
  // Real DS dumps are much larger than their 0x300-byte header. A former 512 KiB ceiling made
  // every real cartridge-sized fixture disappear from the scan while these tiny files passed.
  QFile largeHomebrew(homebrew);
  QVERIFY(largeHomebrew.open(QIODevice::ReadWrite));
  QVERIFY(largeHomebrew.resize(2 * 1024 * 1024));
  largeHomebrew.close();
  // A save beside the ROM, a save state, an archive, and a file wearing the extension that is not
  // a ROM at all: none of these may become a library entry.
  QVERIFY(writeBytes(QStringLiteral("Pokemon Platinum (USA).sav"), QByteArray(0x8000, '\0')));
  QVERIFY(writeBytes(QStringLiteral("Pokemon Platinum (USA).ml1"), QByteArray(0x100, '\0')));
  QVERIFY(writeBytes(QStringLiteral("NotAGame.nds"), QByteArray(0x300, '\0')));
  QVERIFY(writeBytes(QStringLiteral("Bundle.nds.zip"), QByteArrayLiteral("PK")));
  QVERIFY(writeBytes(QStringLiteral("Pokemon Platinum (USA).png"), QByteArrayLiteral("cover")));

  const MelondsScanResult result = MelondsScanner::scan({folder});
  QCOMPARE(result.folders.size(), 1);
  QVERIFY(!result.incomplete);
  QCOMPARE(result.games.size(), 3);
  const auto recordFor = [&result](const QString& path) {
    for (const MelondsGameRecord& game : result.games) {
      if (game.path == path) {
        return game;
      }
    }
    return MelondsGameRecord{};
  };
  const MelondsGameRecord ds = recordFor(licensed);
  QCOMPARE(ds.gameId, QStringLiteral("IPKE"));
  QCOMPARE(ds.gameCode, QStringLiteral("IPKE"));
  // The header's own title, not the file name, and the cover beside the ROM.
  QCOMPARE(ds.title, QStringLiteral("POKEMON PL"));
  QCOMPARE(ds.platform, QStringLiteral("DS"));
  QVERIFY(!ds.dsi);
  QVERIFY(!ds.dsiWare);
  QVERIFY(!ds.homebrew);
  QVERIFY(ds.coverPath.endsWith(QStringLiteral("Pokemon Platinum (USA).png")));
  const MelondsGameRecord dsiRecord = recordFor(dsi);
  QCOMPARE(dsiRecord.platform, QStringLiteral("DSi"));
  QVERIFY(dsiRecord.dsi);
  QVERIFY(dsiRecord.dsiWare);
  const MelondsGameRecord homebrewRecord = recordFor(homebrew);
  QVERIFY(homebrewRecord.homebrew);
  // A dump with no usable game code is identified by its path, so it can never collide with a real
  // code or with another dump.
  QVERIFY(homebrewRecord.gameId.startsWith(QStringLiteral("path:")));
  QVERIFY(homebrewRecord.gameCode.isEmpty());
  // The save, the state, the cover and the archive produce exactly two warnings between them: the
  // file wearing the ROM extension that is not a ROM, and the archive this source does not read
  // yet. A save and a save state are simply not games, so they are skipped without a warning.
  QCOMPARE(result.warnings.size(), 2);
  bool reportedNonRom = false;
  bool reportedArchive = false;
  for (const QString& warning : result.warnings) {
    reportedNonRom = reportedNonRom || warning.contains(QStringLiteral("Not a DS ROM"));
    reportedArchive =
        reportedArchive || warning.contains(QStringLiteral("Archive is not scanned yet"));
  }
  QVERIFY(reportedNonRom);
  QVERIFY(reportedArchive);
  // A folder that is not there is reported as incomplete rather than silently empty, and a second
  // scan of the same folder does not duplicate its games.
  const MelondsScanResult missing =
      MelondsScanner::scan({folder, directory.filePath(QStringLiteral("absent"))});
  QVERIFY(missing.incomplete);
  QCOMPARE(missing.games.size(), 3);
  bool reportedMissing = false;
  for (const QString& warning : missing.warnings) {
    reportedMissing = reportedMissing || warning.contains(QStringLiteral("unavailable"));
  }
  QVERIFY(reportedMissing);
}

void CoreTests::melondsModelCachesGamesAndKeepsThemWhenAScanFails() {
  // The DS cache exists so a scan that fails never empties the library, and so the user's own
  // choices survive a rescan. Both are what this covers.
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString folder = directory.filePath(QStringLiteral("nds"));
  QVERIFY(QDir().mkpath(folder));
  const auto writeRom = [&folder](const QString& name, const QByteArray& title,
                                  const QByteArray& gameCode) -> QString {
    QByteArray header(0x300, '\0');
    header.replace(0x000, title.size(), title);
    header.replace(0x00C, gameCode.size(), gameCode);
    header[0x020] = static_cast<char>(0x40); // a licensed dump: ARM9 offset 0x4000
    const QString path = folder + QLatin1Char('/') + name;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      return {};
    }
    if (file.write(header) != static_cast<qint64>(header.size())) {
      return {};
    }
    file.close();
    return path;
  };
  const QString first = writeRom(QStringLiteral("Alpha.nds"), QByteArrayLiteral("ALPHA GAME"),
                                 QByteArrayLiteral("AAAE"));
  const QString second = writeRom(QStringLiteral("Beta.nds"), QByteArrayLiteral("BETA GAME"),
                                  QByteArrayLiteral("BBBE"));
  QVERIFY(!first.isEmpty());
  QVERIFY(!second.isEmpty());

  const QString databasePath = directory.filePath(QStringLiteral("library.sqlite3"));
  {
    MelondsGameModel model(databasePath);
    QCOMPARE(model.rowCount(), 0);
    model.refreshFromFolders({folder});
    QCOMPARE(model.rowCount(), 2);
    // Rows are ordered by title, so the first one is the Alpha dump.
    const QModelIndex alpha = model.index(0);
    QCOMPARE(alpha.data(GameRoles::Title).toString(), QStringLiteral("ALPHA GAME"));
    QCOMPARE(alpha.data(GameRoles::Source).toString(), QStringLiteral("melonDS"));
    QCOMPARE(alpha.data(GameRoles::Subtitle).toString(), QStringLiteral("melonDS"));
    QCOMPARE(alpha.data(GameRoles::System).toString(), QStringLiteral("ds"));
    QCOMPARE(alpha.data(GameRoles::AppId).toString(), QStringLiteral("AAAE"));
    QCOMPARE(alpha.data(GameRoles::InstallPath).toString(), first);
    QCOMPARE(alpha.data(GameRoles::LaunchTarget).toString(), first);
    model.toggleFavorite(0);
    QVERIFY(model.index(0).data(GameRoles::Favorite).toBool());
    model.toggleHidden(1);
    QVERIFY(model.index(1).data(GameRoles::Hidden).toBool());
    // A rescan of the same folder must not reset the user's own choices.
    model.refreshFromFolders({folder});
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.index(0).data(GameRoles::Favorite).toBool());
    QVERIFY(model.index(1).data(GameRoles::Hidden).toBool());
  }
  {
    // A new model over the same cache: the games and the user's choices are still there, and a
    // folder that is not available right now keeps the library instead of emptying it.
    MelondsGameModel model(databasePath);
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.index(0).data(GameRoles::Favorite).toBool());
    QVERIFY(model.index(1).data(GameRoles::Hidden).toBool());
    model.refreshFromFolders({directory.filePath(QStringLiteral("absent"))});
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.statusText().contains(QStringLiteral("interrupted")));
  }
  // Only the folders the user marked as DS are walked, so another console's folder is left alone.
  const QStringList encoded{
      RomFolderScanner::encode(folder, QStringLiteral("ds")),
      RomFolderScanner::encode(directory.filePath(QStringLiteral("switch")),
                               QStringLiteral("switch")),
      RomFolderScanner::encode(directory.filePath(QStringLiteral("gba")),
                               QStringLiteral("gba"))};
  const QStringList dsFolders = MelondsGameModel::dsFolders(encoded);
  QCOMPARE(dsFolders.size(), 1);
  QCOMPARE(dsFolders.first(), RomFolderScanner::canonicalPath(folder));

  // The games reach the unified library and its source filter through the same roles as any
  // other dedicated source, rather than only existing in the melonDS cache table.
  {
    MelondsGameModel melonds(databasePath);
    QCOMPARE(melonds.rowCount(), 2);
    UnifiedGameModel unified(databasePath);
    unified.addSourceModel(&melonds);
    unified.setSourceEnabled(QStringLiteral("melonDS"), true);
    QCOMPARE(unified.rowCount(), 2);
    LibraryFilterModel filtered;
    filtered.setSourceModel(&unified);
    filtered.setShowHidden(true);
    filtered.setSourceFilter(QStringLiteral("melonDS"));
    QCOMPARE(filtered.rowCount(), 2);
    for (int row = 0; row < filtered.rowCount(); ++row) {
      QCOMPARE(filtered.index(row, 0).data(GameRoles::Source).toString(),
               QStringLiteral("melonDS"));
      QCOMPARE(filtered.index(row, 0).data(GameRoles::System).toString(), QStringLiteral("ds"));
    }
  }
}

void CoreTests::rpcs3ScannerImportsInstalledAndExternalGames() {
  const ConsoleDefinition* ps3Console = ConsoleCatalog::find(QStringLiteral("PS3"));
  QVERIFY(ps3Console != nullptr);
  QCOMPARE(ps3Console->id, QStringLiteral("ps3"));
  QCOMPARE(ps3Console->displayName, QStringLiteral("PlayStation 3"));
  QVERIFY(ps3Console->dedicatedSource);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString home = directory.path();
  const QString root = home + QStringLiteral("/.config/rpcs3");
  createRpcs3Fixture(root);

  const Rpcs3ScanResult result = Rpcs3Scanner::scan({root});
  QVERIFY(!result.incomplete);
  QVERIFY(result.roots.contains(root));
  QVERIFY(result.roots.contains(root + QStringLiteral("/games")));
  QCOMPARE(result.games.size(), 3);
  const auto recordFor = [&result](const QString& id) {
    for (const Rpcs3GameRecord& game : result.games) {
      if (game.gameId == id) {
        return game;
      }
    }
    return Rpcs3GameRecord{};
  };
  const Rpcs3GameRecord installed = recordFor(QStringLiteral("BCUS00001"));
  QCOMPARE(installed.title, QStringLiteral("Homebrew Installed Game"));
  QCOMPARE(installed.category, QStringLiteral("HG"));
  QVERIFY(installed.installed);
  QVERIFY(installed.path.endsWith(QStringLiteral("/USRDIR/EBOOT.BIN")));
  QVERIFY(installed.coverPath.endsWith(QStringLiteral("ICON0.PNG")));
  const Rpcs3GameRecord external = recordFor(QStringLiteral("BLUS00002"));
  QCOMPARE(external.title, QStringLiteral("External PS3 Game"));
  QCOMPARE(external.category, QStringLiteral("DG"));
  QVERIFY(!external.installed);
  QVERIFY(external.path.endsWith(QStringLiteral("/PS3_GAME/USRDIR/EBOOT.BIN")));
  QVERIFY(recordFor(QStringLiteral("BLUS00003")).path.endsWith(
      QStringLiteral("/PS3_GAME/USRDIR/EBOOT.BIN")));
  QVERIFY(recordFor(QStringLiteral("BLUS00004")).gameId.isEmpty());
  bool rejectedUpdate = false;
  for (const QString& warning : result.warnings) {
    rejectedUpdate = rejectedUpdate || warning.contains(QStringLiteral("category GD"));
  }
  QVERIFY(rejectedUpdate);

  const Rpcs3ParamSfo sfo =
      Rpcs3Scanner::readParamSfo(root + QStringLiteral("/dev_hdd0/game/BCUS00001/PARAM.SFO"));
  QCOMPARE(sfo.titleId, QStringLiteral("BCUS00001"));
  QCOMPARE(sfo.title, QStringLiteral("Homebrew Installed Game"));
  QCOMPARE(sfo.category, QStringLiteral("HG"));
}

void CoreTests::rpcs3ModelCachesGamesAndResolvesSaves() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString home = directory.path();
  const QString root = home + QStringLiteral("/.config/rpcs3");
  createRpcs3Fixture(root);
  const QString databasePath = home + QStringLiteral("/library.sqlite3");

  {
    Rpcs3GameModel model(databasePath);
    QCOMPARE(model.rowCount(), 0);
    model.refreshFromRoots({root});
    QCOMPARE(model.rowCount(), 3);
    int externalRow = -1;
    for (int row = 0; row < model.rowCount(); ++row) {
      const QModelIndex index = model.index(row);
      QCOMPARE(index.data(GameRoles::Source).toString(), QStringLiteral("RPCS3"));
      QCOMPARE(index.data(GameRoles::System).toString(), QStringLiteral("ps3"));
      if (index.data(GameRoles::AppId).toString() == QStringLiteral("BLUS00002")) {
        externalRow = row;
      }
    }
    QVERIFY(externalRow >= 0);
    QVERIFY(model.index(externalRow).data(GameRoles::Runner).toString().isEmpty());
    QVERIFY(model.index(externalRow)
                .data(GameRoles::LaunchTarget)
                .toString()
                .endsWith(QStringLiteral("/PS3_GAME/USRDIR/EBOOT.BIN")));
    model.toggleFavorite(externalRow);
    QVERIFY(model.index(externalRow).data(GameRoles::Favorite).toBool());
    if (externalRow == 0) {
      model.toggleHidden(1);
    } else {
      model.toggleHidden(0);
    }
    UnifiedGameModel unified(databasePath);
    unified.addSourceModel(&model);
    unified.setSourceEnabled(QStringLiteral("RPCS3"), true);
    QCOMPARE(unified.rowCount(), 3);
    LibraryFilterModel filtered;
    filtered.setSourceModel(&unified);
    filtered.setShowHidden(true);
    filtered.setSourceFilter(QStringLiteral("RPCS3"));
    QCOMPARE(filtered.rowCount(), 3);
  }
  {
    Rpcs3GameModel model(databasePath);
    QCOMPARE(model.rowCount(), 3);
    bool favorite = false;
    bool hidden = false;
    for (int row = 0; row < model.rowCount(); ++row) {
      favorite = favorite || model.index(row).data(GameRoles::Favorite).toBool();
      hidden = hidden || model.index(row).data(GameRoles::Hidden).toBool();
    }
    QVERIFY(favorite);
    QVERIFY(hidden);
    model.refreshFromRoots({home + QStringLiteral("/absent")});
    QCOMPARE(model.rowCount(), 3);
    QVERIFY(model.statusText().contains(QStringLiteral("interrupted")));
  }

  const QStringList encoded{
      RomFolderScanner::encode(root + QStringLiteral("/roms"), QStringLiteral("ps3")),
      RomFolderScanner::encode(home + QStringLiteral("/switch"), QStringLiteral("switch"))};
  const QStringList ps3Folders = Rpcs3GameModel::ps3Folders(encoded);
  QCOMPARE(ps3Folders.size(), 1);
  QCOMPARE(ps3Folders.first(), RomFolderScanner::canonicalPath(root + QStringLiteral("/roms")));

  const QString externalGame =
      root + QStringLiteral("/external/External PS3 Game/PS3_GAME/USRDIR/EBOOT.BIN");
  const QJsonObject context{{"source", "RPCS3"},
                            {"game", externalGame},
                            {"core", ""},
                            {"flatpak", false},
                            {"id", "BLUS00002"},
                            {"runner", "DG"},
                            {"target", externalGame}};
  const SaveLayout saves = resolveSaveLayout(context, home, {});
  QCOMPARE(saves.trees.size(), 1);
  QCOMPARE(saves.trees.first(),
           root + QStringLiteral("/dev_hdd0/home/00000001/savedata/BLUS00002-SAVEDATA"));
  QVERIFY(saves.shared);
  QVERIFY(saves.allowEmptySnapshot);
  const SaveLayout noSaves = resolveSaveLayout(
      QJsonObject{{"source", "RPCS3"}, {"game", externalGame}, {"id", "BLUS99999"},
                  {"target", externalGame}, {"flatpak", false}},
      home, {});
  QVERIFY(noSaves.trees.isEmpty());
  QVERIFY(noSaves.valid());
}

void CoreTests::rpcs3LauncherBuildsSafeCommands() {
  const QString path = QStringLiteral("/games/PS3_GAME/USRDIR/EBOOT.BIN");
  const LaunchCommand native =
      GameLauncher::rpcs3Command(QStringLiteral("BLUS00002"), path, false);
  QCOMPARE(native.program, QStringLiteral("rpcs3"));
  QCOMPARE(native.arguments, QStringList({QStringLiteral("--no-gui"), path}));
  const LaunchCommand token =
      GameLauncher::rpcs3Command(QStringLiteral("BLUS00002"), {}, false);
  QCOMPARE(token.arguments.constLast(), QStringLiteral("%RPCS3_GAMEID%:BLUS00002"));
  const LaunchCommand flatpak =
      GameLauncher::rpcs3Command(QStringLiteral("BLUS00002"), path, true);
  QCOMPARE(flatpak.program, QStringLiteral("flatpak"));
  QCOMPARE(flatpak.arguments.mid(0, 3),
           QStringList({QStringLiteral("run"), QStringLiteral("net.rpcs3.RPCS3"),
                        QStringLiteral("--no-gui")}));
  QVERIFY(!GameLauncher::rpcs3Command(QStringLiteral("bad;id"), {}, false).isValid());
  QVERIFY(!GameLauncher::rpcs3Command(QStringLiteral("BLUS00002"),
                                      QStringLiteral("/games/notes.txt"), false)
               .isValid());
}

void CoreTests::ppssppScannerReadsPbpAndHomebrew() {
  const ConsoleDefinition* pspConsole = ConsoleCatalog::find(QStringLiteral("PSP"));
  QVERIFY(pspConsole != nullptr);
  QCOMPARE(pspConsole->id, QStringLiteral("psp"));
  QCOMPARE(pspConsole->displayName, QStringLiteral("PlayStation Portable"));
  QVERIFY(pspConsole->dedicatedSource);
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString home = directory.path();
  const QString root = home + QStringLiteral("/.config/ppsspp");
  const QString roms = home + QStringLiteral("/roms/PSP");
  createPpssppFixture(root, roms);

  const PspScanResult result = PpssppScanner::scan({root}, {roms});
  QVERIFY(!result.incomplete);
  QVERIFY(result.roots.contains(root));
  QVERIFY(result.roots.contains(root + QStringLiteral("/pinned")));
  QVERIFY(result.roots.contains(roms));
  QCOMPARE(result.games.size(), 4);
  const auto recordFor = [&result](const QString& id) {
    for (const PspGameRecord& game : result.games) {
      if (game.gameId == id) {
        return game;
      }
    }
    return PspGameRecord{};
  };
  const PspGameRecord homebrew = recordFor(QStringLiteral("ULUS00002"));
  QCOMPARE(homebrew.title, QStringLiteral("PSP Homebrew"));
  QCOMPARE(homebrew.discId, QStringLiteral("ULUS00002"));
  QCOMPARE(homebrew.discVersion, QStringLiteral("1.00"));
  QCOMPARE(homebrew.region, QStringLiteral("USA"));
  QVERIFY(!homebrew.homebrew);
  QVERIFY(homebrew.path.endsWith(QStringLiteral("/PSP/GAME/2048/EBOOT.PBP")));
  QVERIFY(recordFor(QStringLiteral("ULUS00001")).path.endsWith(QStringLiteral("Recent Game.pbp")));
  QVERIFY(recordFor(QStringLiteral("ULUS00003")).path.endsWith(QStringLiteral("Pinned Game.pbp")));
  bool pathIdentity = false;
  bool rejectedBroken = false;
  for (const PspGameRecord& game : result.games) {
    pathIdentity = pathIdentity || game.gameId.startsWith(QStringLiteral("path:")) || game.homebrew;
  }
  for (const QString& warning : result.warnings) {
    rejectedBroken = rejectedBroken || warning.contains(QStringLiteral("no DISC_ID"));
  }
  QVERIFY(pathIdentity);
  QVERIFY(rejectedBroken);
  const PspParamSfo sfo =
      PpssppScanner::readParamSfoFromPbp(
          roms + QStringLiteral("/PSP/GAME/2048/EBOOT.PBP"));
  QCOMPARE(sfo.discId, QStringLiteral("ULUS00002"));
  QCOMPARE(sfo.discVersion, QStringLiteral("1.00"));
}

void CoreTests::ppssppModelCachesGamesAndResolvesSaves() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString home = directory.path();
  const QString root = home + QStringLiteral("/.config/ppsspp");
  const QString roms = home + QStringLiteral("/roms/PSP");
  createPpssppFixture(root, roms);
  const QString databasePath = home + QStringLiteral("/library.sqlite3");
  {
    PpssppGameModel model(databasePath);
    model.refreshFromRoots({root}, {roms});
    QCOMPARE(model.rowCount(), 4);
    int gameRow = -1;
    for (int row = 0; row < model.rowCount(); ++row) {
      QCOMPARE(model.index(row).data(GameRoles::Source).toString(), QStringLiteral("PPSSPP"));
      QCOMPARE(model.index(row).data(GameRoles::System).toString(), QStringLiteral("psp"));
      if (model.index(row).data(GameRoles::AppId).toString() == QStringLiteral("ULUS00002")) {
        gameRow = row;
      }
    }
    QVERIFY(gameRow >= 0);
    QCOMPARE(model.index(gameRow).data(GameRoles::Title).toString(),
             QStringLiteral("PSP Homebrew"));
    model.toggleFavorite(gameRow);
    QVERIFY(model.index(gameRow).data(GameRoles::Favorite).toBool());
    UnifiedGameModel unified(databasePath);
    unified.addSourceModel(&model);
    unified.setSourceEnabled(QStringLiteral("PPSSPP"), true);
    QCOMPARE(unified.rowCount(), 4);
    LibraryFilterModel filtered;
    filtered.setSourceModel(&unified);
    filtered.setShowHidden(true);
    filtered.setSourceFilter(QStringLiteral("PPSSPP"));
    QCOMPARE(filtered.rowCount(), 4);
  }
  {
    PpssppGameModel model(databasePath);
    QCOMPARE(model.rowCount(), 4);
    bool favorite = false;
    for (int row = 0; row < model.rowCount(); ++row) {
      favorite = favorite || model.index(row).data(GameRoles::Favorite).toBool();
    }
    QVERIFY(favorite);
    model.refreshFromRoots({home + QStringLiteral("/absent")}, {});
    QCOMPARE(model.rowCount(), 4);
    QVERIFY(model.statusText().contains(QStringLiteral("interrupted")));
  }

  const QStringList encoded{
      RomFolderScanner::encode(roms, QStringLiteral("psp")),
      RomFolderScanner::encode(home + QStringLiteral("/switch"), QStringLiteral("switch"))};
  const QStringList pspFolders = PpssppGameModel::pspFolders(encoded);
  QCOMPARE(pspFolders.size(), 1);
  QCOMPARE(pspFolders.first(), RomFolderScanner::canonicalPath(roms));

  const QJsonObject context{{"source", "PPSSPP"},
                            {"game", roms + QStringLiteral("/PSP/GAME/2048/EBOOT.PBP")},
                            {"id", "ULUS00002"},
                            {"flatpak", false},
                            {"target", roms + QStringLiteral("/PSP/GAME/2048/EBOOT.PBP")}};
  const SaveLayout saves = resolveSaveLayout(context, home, {});
  QCOMPARE(saves.trees.size(), 1);
  QCOMPARE(saves.trees.first(), root + QStringLiteral("/PSP/SAVEDATA/ULUS00002SAVE"));
  QVERIFY(saves.shared);
  QVERIFY(saves.allowEmptySnapshot);
}

void CoreTests::ppssppLauncherBuildsSafeCommands() {
  const QString path = QStringLiteral("/games/PSP Homebrew.pbp");
  const LaunchCommand native = GameLauncher::ppssppCommand(path, false);
  QCOMPARE(native.program, QStringLiteral("PPSSPPSDL"));
  QCOMPARE(native.arguments, QStringList({path}));
  const LaunchCommand flatpak = GameLauncher::ppssppCommand(path, true);
  QVERIFY(!flatpak.isValid());
  QVERIFY(!GameLauncher::ppssppFlatpakCanLoad(path));
  const QString sandboxPath =
      QDir::homePath() + QStringLiteral("/.var/app/org.ppsspp.PPSSPP/data/ppsspp/game.pbp");
  const LaunchCommand sandbox = GameLauncher::ppssppCommand(sandboxPath, true);
  QCOMPARE(sandbox.program, QStringLiteral("flatpak"));
  QCOMPARE(sandbox.arguments.mid(0, 2),
           QStringList({QStringLiteral("run"), QStringLiteral("org.ppsspp.PPSSPP")}));
  QCOMPARE(sandbox.arguments.constLast(), sandboxPath);
  QVERIFY(!GameLauncher::ppssppCommand(QStringLiteral("/games/notes.txt"), false).isValid());
}

void CoreTests::pcsx2EmulogAttributesTheLoadedGame() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString logPath = directory.path() + QStringLiteral("/logs/emulog.txt");
  const auto writeLog = [&logPath](const QByteArray& bytes, bool append) {
    if (append) {
      QFile file(logPath);
      return file.open(QIODevice::WriteOnly | QIODevice::Append) &&
             file.write(bytes) == bytes.size();
    }
    QDir().mkpath(QFileInfo(logPath).absolutePath());
    QFile file(logPath);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           file.write(bytes) == bytes.size();
  };
  QVERIFY(writeLog(
      QByteArrayLiteral("00:00:01 Disc changed to Game A.iso.\n"
                        "  Name: Game A\n"
                        "  Serial: SLUS-20001\n"
                        "  Version: 1.00\n"
                        "  CRC: 11111111\n"),
      false));

  const std::unique_ptr<AttributionAdapter::Adapter> adapter =
      AttributionAdapter::pcsx2Emulog(directory.path());
  const AttributionAdapter::IdentityResolver resolve = [](const QString& identity,
                                                          const QString& emulator) {
    if (emulator != QStringLiteral("PCSX2")) return QString{};
    if (identity == QStringLiteral("SLUS-20001")) return QStringLiteral("/games/a.iso");
    if (identity == QStringLiteral("SLUS-20002")) return QStringLiteral("/games/b.iso");
    return QString{};
  };
  const auto attribute = [&](qint64 now) {
    return adapter->attribute(QStringLiteral("PCSX2"), 10, 100, now, resolve);
  };

  AttributionAdapter::Result result = attribute(1000);
  QCOMPARE(result.gamePath, QStringLiteral("/games/a.iso"));
  QVERIFY(!result.stale);
  QVERIFY(!result.refused);

  QVERIFY(writeLog(
      QByteArrayLiteral("00:00:09 Disc changed to Game B.iso.\n"
                        "  Name: Game B\n"
                        "  Serial: SLUS-20002\n"
                        "  Version: 1.01\n"
                        "  CRC: 22222222\n"),
      true));
  result = attribute(1001);
  QCOMPARE(result.gamePath, QStringLiteral("/games/b.iso"));
  QVERIFY(!result.stale);

  QVERIFY(writeLog(
      QByteArrayLiteral("00:00:15 Disc changed to Unknown.iso.\n"
                        "  Name: Unknown\n"
                        "  Serial: SLUS-99999\n"
                        "  Version: 1.00\n"),
      true));
  result = attribute(1002);
  QVERIFY(result.gamePath.isEmpty());
  QVERIFY(result.refused);

  QVERIFY(writeLog(
      QByteArrayLiteral("00:00:20 Disc changed to Game A again.iso.\n"
                        "  Name: Game A\n"
                        "  Serial: SLUS-20001\n"
                        "  Version: 1.00\n"),
      true));
  result = attribute(1003);
  QCOMPARE(result.gamePath, QStringLiteral("/games/a.iso"));

  // Truncation is a new PCSX2 run, so the old tail cannot be appended to the new log.
  QVERIFY(writeLog(
      QByteArrayLiteral("00:00:01 Disc changed to Game B.iso.\n"
                        "  Name: Game B\n"
                        "  Serial: SLUS-20002\n"
                        "  Version: 1.01\n"),
      false));
  result = attribute(1004);
  QCOMPARE(result.gamePath, QStringLiteral("/games/b.iso"));

  QVERIFY(QFile::remove(logPath));
  result = attribute(1005);
  QCOMPARE(result.gamePath, QStringLiteral("/games/b.iso"));
  QVERIFY(result.stale);
}

void CoreTests::dolphinTimePlayedAttributesTheLoadedGame() {
  // Dolphin rewrites TimePlayed.ini while emulation is running, so the file is a heartbeat for
  // the game currently loaded. It holds a cumulative total per disc id, which is why most of
  // what follows is about what must not be attributed.
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString iniPath = directory.filePath(QStringLiteral("TimePlayed.ini"));
  // Dolphin writes through a temporary file and a rename, so the fixture replaces the file on
  // every write instead of editing it in place. Two writes have to differ in modification time
  // for the reader to notice them, hence the waits between them.
  const auto write = [&iniPath](const QVector<QPair<QString, quint64>>& totals) {
    QByteArray body = QByteArrayLiteral("[TimePlayed]\n");
    for (const auto& entry : totals) {
      body += QStringLiteral("%1 = 0x%2\n")
                  .arg(entry.first, QString::number(entry.second, 16).rightJustified(
                                        16, QLatin1Char('0')))
                  .toUtf8();
    }
    const QString temporary = iniPath + QStringLiteral(".tmp");
    QFile file(temporary);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(body), static_cast<qint64>(body.size()));
    file.close();
    if (QFileInfo::exists(iniPath)) {
      QVERIFY(QFile::remove(iniPath));
    }
    QVERIFY(QFile::rename(temporary, iniPath));
  };
  const auto resolve = [](const QString& identity, const QString& emulator) -> QString {
    if (emulator != QStringLiteral("Dolphin")) {
      return {};
    }
    if (identity == QStringLiteral("GHQE7D")) {
      return QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz");
    }
    if (identity == QStringLiteral("GYQE01")) {
      return QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz");
    }
    return {};
  };
  const std::unique_ptr<AttributionAdapter::Adapter> adapter =
      AttributionAdapter::dolphinTimePlayed(directory.path());
  QVERIFY(adapter != nullptr);
  QCOMPARE(adapter->emulator(), QStringLiteral("Dolphin"));
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  const auto attribute = [&adapter, &resolve, now](qint64 at) {
    return adapter->attribute(QStringLiteral("Dolphin"), 4242, 5150, at, resolve);
  };

  // Nothing to read yet. A call for another emulator, another process, an unknown start time,
  // or without a way to resolve an identity attributes nothing.
  QVERIFY(!attribute(now).attributed());
  QVERIFY(!adapter->attribute(QStringLiteral("PCSX2"), 4242, 5150, now, resolve).attributed());
  QVERIFY(!adapter->attribute(QStringLiteral("Dolphin"), 0, 5150, now, resolve).attributed());
  QVERIFY(!adapter->attribute(QStringLiteral("Dolphin"), 4242, -1, now, resolve).attributed());
  QVERIFY(!adapter->attribute(QStringLiteral("Dolphin"), 4242, 5150, now, {}).attributed());

  // First sight records what the file holds and attributes nothing: a cumulative total only
  // proves that something changed since it was observed. The game is attributed by the write
  // that follows, which is Dolphin's own first heartbeat.
  write({{QStringLiteral("GHQE7D"), 1000}, {QStringLiteral("GYQE01"), 500}});
  QVERIFY(!attribute(now).attributed());
  QVERIFY(!attribute(now).attributed());

  // The game the library knows advanced, so that is the game loaded.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 30000}, {QStringLiteral("GYQE01"), 500}});
  AttributionAdapter::Result result = attribute(now);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"));
  QVERIFY(!result.stale);
  QVERIFY(!result.refused);

  // A rewritten but unchanged record keeps the game already confirmed, so a session does not
  // end between Dolphin's heartbeats.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 30000}, {QStringLiteral("GYQE01"), 500}});
  result = attribute(now);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"));
  QVERIFY(!result.stale);
  QVERIFY(!result.refused);

  // Another game loaded inside the same process is followed. The process identity is unchanged,
  // and the emulator's own record is the only thing that says the game changed.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 30000}, {QStringLiteral("GYQE01"), 9000}});
  result = attribute(now);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz"));
  QVERIFY(!result.stale);

  // Two games advancing between two polls is ambiguous, so that poll keeps the game it already
  // confirmed instead of guessing between them.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 60000},
         {QStringLiteral("GYQE01"), 15000},
         {QStringLiteral("ZZZZZZ"), 4000}});
  result = attribute(now);
  QVERIFY(result.refused);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz"));

  // The poll after that sees a single game advancing and resolves it.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 60000},
         {QStringLiteral("GYQE01"), 21000},
         {QStringLiteral("ZZZZZZ"), 4000}});
  result = attribute(now);
  QVERIFY(!result.refused);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz"));

  // A heartbeat that stopped is a paused game, not a closed one: the confirmed game is kept and
  // marked as no longer being refreshed.
  result = attribute(now + 3600);
  QVERIFY(result.stale);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz"));

  // A game the library cannot name advanced on its own. It is the only evidence of what is
  // loaded now, so the confirmed game is withdrawn: the play has moved on, and crediting it to
  // the game before would be exactly the misattribution this record exists to prevent.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 60000},
         {QStringLiteral("GYQE01"), 21000},
         {QStringLiteral("ZZZZZZ"), 9000}});
  result = attribute(now);
  QVERIFY(result.refused);
  QVERIFY(!result.attributed());

  // A known game advancing again re-confirms itself, so the withdrawal is not sticky.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 60000},
         {QStringLiteral("GYQE01"), 27000},
         {QStringLiteral("ZZZZZZ"), 9000}});
  result = attribute(now);
  QVERIFY(!result.refused);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz"));

  // A record whose totals went backwards is a different record, so it rebases and attributes
  // nothing from it rather than reading the drop as a game change.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 100}, {QStringLiteral("GYQE01"), 50}});
  result = attribute(now);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Mario Superstar Baseball.rvz"));
  QVERIFY(!result.refused);
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 700}, {QStringLiteral("GYQE01"), 50}});
  QCOMPARE(attribute(now).gamePath, QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"));

  // The same for a record that lost a game, which is a shorter file.
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 700}});
  result = attribute(now);
  QCOMPARE(result.gamePath, QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"));
  QVERIFY(!result.refused);
  QTest::qWait(5);
  write({{QStringLiteral("GHQE7D"), 1900}});
  QCOMPARE(attribute(now).gamePath, QStringLiteral("/games/gamecube/Simpsons Hit and Run.rvz"));
}

void CoreTests::verifiedRecordAdoptsATitleAttributedSession() {
  // A game Dolphin loaded from its own file picker is attributed from the window title until
  // Dolphin's own record confirms it, a few seconds later. That is one play session, so the
  // session keeps its row and takes the verified identity. Left to the title grace, or ended and
  // restarted, it either billed the same play twice or split one play into two rows and asked for
  // a second source rescan in the middle of it.
  const QString connection = QStringLiteral("test-title-takeover");
  QSqlDatabase database;
  QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));
  QProcess standIn;
  standIn.start(QStringLiteral("/bin/sh"),
                {QStringLiteral("-c"), QStringLiteral("sleep 120")});
  QVERIFY(standIn.waitForStarted(5000));
  const qint64 pid = standIn.processId();
  const QString game = QStringLiteral("/roms/takeover.rvz");
  SessionMatch byTitle;
  byTitle.pid = pid;
  // procStart <= 0 marks a title match.
  byTitle.procStart = -1;
  byTitle.gamePath = game;
  byTitle.emulator = QStringLiteral("Dolphin");
  byTitle.rescanSource = QStringLiteral("Dolphin");
  // The same game, now proved by the emulator's own record, which carries the process identity.
  SessionMatch byRecord = byTitle;
  byRecord.procStart = 4242;

  qint64 nowMs = 0;
  SessionRecorder recorder(database, [&nowMs] { return nowMs; });
  recorder.setFlushIntervalMs(1);
  // Three polls of title attribution, then the record confirms the same game.
  for (int poll = 0; poll < 3; ++poll) {
    nowMs += 5000;
    recorder.sync({byTitle}, 1000 + poll * 5);
  }
  QCOMPARE(recorder.activeCount(), 1);
  nowMs += 5000;
  recorder.sync({byRecord}, 1020);
  // The session was adopted rather than split: one row for the whole play, still open, with
  // nothing closed behind it.
  QCOMPARE(recorder.activeCount(), 1);
  {
    QSqlQuery query(database);
    QVERIFY(
        query.exec(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(ended_at), 0) FROM play_sessions")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
    QCOMPARE(query.value(1).toLongLong(), 0);
  }
  // Billing continues on the same row, so the play is not interrupted by the adoption.
  nowMs += 5000;
  recorder.sync({byRecord}, 1025);
  nowMs += 5000;
  recorder.sync({byRecord}, 1030);
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(
        QStringLiteral("SELECT COUNT(*), COALESCE(SUM(seconds), 0) FROM play_sessions")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
    // Five polls of play, from the first title poll to the last sync above.
    QCOMPARE(query.value(1).toLongLong(), 25);
  }
  // A record that names a different game than the title did is not adopted: the title session
  // has been proved wrong, so it ends at this boundary and the record's game takes over.
  QProcess second;
  second.start(QStringLiteral("/bin/sh"),
               {QStringLiteral("-c"), QStringLiteral("sleep 120")});
  QVERIFY(second.waitForStarted(5000));
  SessionMatch misnamed;
  misnamed.pid = second.processId();
  misnamed.procStart = -1;
  misnamed.gamePath = QStringLiteral("/roms/misnamed.rvz");
  misnamed.emulator = QStringLiteral("Dolphin");
  SessionMatch correct = misnamed;
  correct.procStart = 7777;
  correct.gamePath = QStringLiteral("/roms/correct.rvz");
  nowMs += 5000;
  recorder.sync({byRecord, misnamed}, 1100);
  nowMs += 5000;
  recorder.sync({byRecord, misnamed}, 1105);
  QCOMPARE(recorder.activeCount(), 2);
  nowMs += 5000;
  recorder.sync({byRecord, correct}, 1110);
  QCOMPARE(recorder.activeCount(), 2);
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM play_sessions WHERE game_path = "
                                      "'/roms/misnamed.rvz' AND ended_at > 0")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM play_sessions WHERE game_path = "
                                      "'/roms/correct.rvz' AND ended_at = 0")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 1);
  }
  second.kill();
  second.waitForFinished(3000);
  standIn.kill();
  standIn.waitForFinished(3000);
  nowMs += 5000;
  recorder.sync({}, 2000);
  QCOMPARE(recorder.activeCount(), 0);
}

void CoreTests::sessionPlaytimeReconcilesImportedAndRecorded() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-reconcile");
  const QString game = QStringLiteral("/games/a.nsp");
  const auto displayed = [&](PlaySessionStore& store, qint64 imported) {
    return store.displaySeconds(game, imported);
  };
  const auto addSession = [&](qint64 startedAt, qint64 seconds) {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 id = SessionDatabase::beginSession(database, game, "Ryujinx", startedAt, 5, 5);
    QVERIFY(id > 0);
    if (seconds > 0) QVERIFY(SessionDatabase::endSession(database, id, startedAt + seconds, seconds));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  };

  {
    // A player had 600s in the emulator before Omakade ever saw it, so the first
    // observation captures a 600 baseline and the watermark that goes with it.
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 600);
    QCOMPARE(displayed(store, 600), qint64(600));
  }
  {
    // They then played 900s inside the emulator with recording off, so its counter
    // now reads 1500. The next library scan observes that new figure. Omakade still
    // shows 1500, because it never recorded any of it.
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 1500);
    QCOMPARE(displayed(store, 1500), qint64(1500));
  }
  {
    // Now they play 300s with Omakade recording. The counter has not moved since it
    // was last observed, so it cannot include this session, and the 300s is added.
    // This is the case that used to be lost: the stale 1500 won the max and 300
    // real seconds counted as nothing.
    addSession(200, 300);
    PlaySessionStore store(path);
    QCOMPARE(displayed(store, 1500), qint64(1800));
  }
  {
    // The emulator exits and finally writes its own counter, which now includes
    // that same 300s. The delta returns to zero and it is not counted twice.
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 1800);
    QCOMPARE(displayed(store, 1800), qint64(1800));
  }
  // An observation that lands while a session for the game is still open must not move
  // the watermark: the emulator writes its counter on exit and the recorder closes the
  // session seconds later, so in that window the counter already includes a session the
  // recorded total does not. Pinning it there would credit the session's unflushed
  // seconds twice. The counter is 2400 against a true cumulative play of 2400.
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 open =
        SessionDatabase::beginSession(database, game, "Ryujinx", 2000, 9, 9);
    QVERIFY(open > 0);
    // 870s flushed so far, with 30s more in flight.
    QVERIFY(SessionDatabase::updateProgress(database, open, 870, 2000));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  {
    // An independent connection, so the count is read the way the store reads it.
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QCOMPARE(SessionDatabase::openSessionsForPath(database, game), 1);
    QCOMPARE(SessionDatabase::openSessionsForPath(database, QStringLiteral("/games/other.nsp")), 0);
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  {
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 2400);
    // The session is open, so the counter is not pinned and the conservative merge
    // applies. No play is invented either way.
    QVERIFY(store.displaySeconds(game, 2400) <= 2400);
  }
  {
    // The recorder closes the session with its full 900 seconds.
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 id = [&] {
      for (const auto& row : SessionDatabase::openSessions(database))
        return row.id;
      return qint64(0);
    }();
    QVERIFY(id > 0);
    QVERIFY(SessionDatabase::endSession(database, id, 2900, 900));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  {
    // 1500 imported before this session, 900 recorded by it: 2400 is the truth, and the
    // total must match it rather than exceeding it by the unflushed remainder.
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 2400);
    QCOMPARE(store.displaySeconds(game, 2400), qint64(2400));
  }
  // A source with no emulator counter of its own has no import to reconcile: the
  // recorded time is the whole of it.
  QCOMPARE(SessionDatabase::reconcileImportedAndTracked(-1, 0, 420,
                                                        SessionDatabase::ImportWatermark{}),
           qint64(420));
  // The migration is the highest-risk part of this change: it runs against every
  // existing installation, and a mistake moves everyone's totals on upgrade. This
  // builds a pre-upgrade database by hand and asserts the migration reproduces exactly
  // what each game displayed before.
  {
    QTemporaryDir legacy;
    QVERIFY(legacy.isValid());
    const QString legacyPath = legacy.filePath(QStringLiteral("library.sqlite3"));
    const QString legacyConnection = QStringLiteral("test-reconcile-upgrade");
    struct Legacy {
      const char* game;
      qint64 baseline;
      qint64 tracked;
      qint64 imported;
    };
    const Legacy rows[] = {
        {"/games/imported-ahead.nsp", 600, 300, 900},
        {"/games/baseline-ahead.nsp", 600, 300, 1500},
        {"/games/no-sessions.nsp", 800, 0, 800},
        {"/games/zero-baseline.nsp", 0, 600, 600},
        {"/games/stale-import.nsp", 300, 300, 61},
    };
    {
      QSqlDatabase database;
      QVERIFY(SessionDatabase::open(database, legacyPath, legacyConnection));
      QSqlQuery query(database);
      // The pre-upgrade table: no watermark columns at all.
      QVERIFY(query.exec(QStringLiteral("DROP TABLE play_baselines")));
      QVERIFY(query.exec(QStringLiteral(
          "CREATE TABLE play_baselines (game_path TEXT PRIMARY KEY, baseline_seconds INTEGER "
          "NOT NULL DEFAULT 0, captured_at INTEGER NOT NULL, schema INTEGER NOT NULL DEFAULT 1)")));
      for (const Legacy& row : rows) {
        QSqlQuery insert(database);
        insert.prepare(QStringLiteral(
            "INSERT INTO play_baselines(game_path, baseline_seconds, captured_at) VALUES(?,?,?)"));
        insert.addBindValue(QString::fromLatin1(row.game));
        insert.addBindValue(row.baseline);
        insert.addBindValue(100);
        QVERIFY2(insert.exec(), qPrintable(insert.lastError().text()));
        if (row.tracked > 0) {
          const qint64 id = SessionDatabase::beginSession(
              database, QString::fromLatin1(row.game), QStringLiteral("Ryujinx"), 200, 5, 5);
          QVERIFY(id > 0);
          QVERIFY(SessionDatabase::endSession(database, id, 200 + row.tracked, row.tracked));
        }
      }
      database.close();
      database = {};
      QSqlDatabase::removeDatabase(legacyConnection);
    }
    // Opening runs the migration.
    PlaySessionStore store(legacyPath);
    for (const Legacy& row : rows) {
      const qint64 today = qMax<qint64>(row.imported, row.baseline + row.tracked);
      const qint64 after = store.displaySeconds(QString::fromLatin1(row.game), row.imported);
      QVERIFY2(after == today,
               qPrintable(QStringLiteral("upgrade changed %1: was %2 now %3")
                              .arg(QString::fromLatin1(row.game))
                              .arg(today)
                              .arg(after)));
    }
  }
  // The two properties that make reconciliation safe, swept across the space the
  // app can actually be in: a total is never lowered below what the sources already
  // display, and it is never raised by more than the recorded time the imported
  // counter cannot already include. The second is what stops a counter the
  // emulator later rewrites from being paid for the same session twice.
  for (qint64 imported = 0; imported <= 3000; imported += 500) {
    for (qint64 baseline = 0; baseline <= 3000; baseline += 1000) {
      for (qint64 tracked = 0; tracked <= 3000; tracked += 1000) {
        for (qint64 watermarkImported : {-1LL, 1000LL, 1500LL}) {
          for (qint64 watermarkObserved : {-1LL, 0LL, 300LL}) {
            const SessionDatabase::ImportWatermark watermark{
                .importedSeconds = watermarkImported,
                .observedSeconds = watermarkObserved,
                .baselineSeconds = baseline};
            const qint64 got =
                SessionDatabase::reconcileImportedAndTracked(imported, baseline, tracked, watermark);
            const qint64 floor = qMax(imported, baseline + tracked);
            const QString where = QStringLiteral("imported=%1 baseline=%2 tracked=%3 watermark=%4/%5")
                                      .arg(imported)
                                      .arg(baseline)
                                      .arg(tracked)
                                      .arg(watermarkImported)
                                      .arg(watermarkObserved);
            QVERIFY2(got >= floor,
                     qPrintable(QStringLiteral("lowered the total for %1").arg(where)));
            // Only a counter that still reads what was last observed can be missing
            // anything recorded since.
            const bool current = watermarkImported >= 0 && watermarkObserved >= 0 &&
                                 imported == watermarkImported;
            const qint64 credited = current ? qMax<qint64>(0, tracked - watermarkObserved) : 0;
            QVERIFY2(got <= floor + credited,
                     qPrintable(QStringLiteral("added more than the counter could be missing for %1")
                                    .arg(where)));
          }
        }
      }
    }
  }
}

void CoreTests::discordPresenceFramesAndActivity() {
  // Discord's framing is a little-endian opcode, a little-endian length, then the
  // JSON payload. Getting this wrong is silent: Discord simply never answers.
  const QByteArray handshake = DiscordPresence::frame(0, QByteArrayLiteral("{\"v\":1}"));
  QCOMPARE(handshake.size(), 15);
  QCOMPARE(handshake.left(4), QByteArray::fromHex("00000000"));
  QCOMPARE(handshake.mid(4, 4), QByteArray::fromHex("07000000"));
  QCOMPARE(handshake.mid(8), QByteArrayLiteral("{\"v\":1}"));

  const QJsonObject hello =
      QJsonDocument::fromJson(DiscordPresence::handshakePayload(QStringLiteral("123456789")))
          .object();
  QCOMPARE(hello.value(QStringLiteral("v")).toInt(), 1);
  QCOMPARE(hello.value(QStringLiteral("client_id")).toString(), QStringLiteral("123456789"));

  // A SET_ACTIVITY command always carries a nonce, which is how Discord's reply is
  // matched to this request.
  const QJsonObject activity = DiscordPresence::sessionActivity(
      QStringLiteral("Metroid Dread"), QStringLiteral("Ryujinx"), 1700000000, 1);
  const QJsonObject command = QJsonDocument::fromJson(DiscordPresence::activityPayload(
                                                          activity, QStringLiteral("abc"), 4242))
                                  .object();
  QCOMPARE(command.value(QStringLiteral("cmd")).toString(), QStringLiteral("SET_ACTIVITY"));
  QCOMPARE(command.value(QStringLiteral("nonce")).toString(), QStringLiteral("abc"));
  const QJsonObject args = command.value(QStringLiteral("args")).toObject();
  QCOMPARE(args.value(QStringLiteral("pid")).toInteger(), qint64(4242));
  const QJsonObject sent = args.value(QStringLiteral("activity")).toObject();
  QCOMPARE(sent.value(QStringLiteral("details")).toString(), QStringLiteral("Metroid Dread"));
  QCOMPARE(sent.value(QStringLiteral("state")).toString(), QStringLiteral("Ryujinx"));
  QCOMPARE(sent.value(QStringLiteral("timestamps"))
               .toObject()
               .value(QStringLiteral("start"))
               .toInteger(),
           qint64(1700000000));

  // Clearing the presence sends an explicit null activity rather than an empty one,
  // which is what Discord reads as "stop showing the last game".
  const QJsonObject clear = QJsonDocument::fromJson(
                                DiscordPresence::activityPayload({}, QStringLiteral("abc"), 4242))
                                .object();
  QVERIFY(clear.value(QStringLiteral("args"))
              .toObject()
              .value(QStringLiteral("activity"))
              .isNull());

  // A game with no name has nothing to publish, and a second running game is only
  // reported as a count so the first game stays the headline.
  QVERIFY(DiscordPresence::sessionActivity(QString{}, QStringLiteral("Ryujinx"), 0, 1).isEmpty());
  const QJsonObject two = DiscordPresence::sessionActivity(
      QStringLiteral("Metroid Dread"), QStringLiteral("Ryujinx"), 0, 2);
  QCOMPARE(two.value(QStringLiteral("state")).toString(),
           QStringLiteral("2 games via Ryujinx"));
  // No start time means no elapsed timer rather than a timer starting at zero.
  QVERIFY(!two.contains(QStringLiteral("timestamps")));
  // Nothing the player did not ask to publish: no paths, no user details.
  QCOMPARE(two.size(), 2);
  QVERIFY(!two.value(QStringLiteral("details")).toString().contains(QLatin1Char('/')));

  // The socket name is searched with Discord's own suffix range, including inside a
  // sandboxed client's own runtime directory.
  const QStringList sockets =
      DiscordPresence::socketCandidates(QStringLiteral("/run/user/1000"));
  QVERIFY(sockets.contains(QStringLiteral("/run/user/1000/discord-ipc-0")));
  QVERIFY(sockets.contains(QStringLiteral("/run/user/1000/discord-ipc-5")));
  QVERIFY(DiscordPresence::socketCandidates(QString{}).isEmpty());
}

void CoreTests::discordPresenceTalksToADiscordSocket() {
  // A real round trip against a stand-in Discord, so the framing, the handshake and
  // the command reply are all exercised over a real socket rather than against a
  // stub of our own functions.
  //
  // The stand-in is a blocking AF_UNIX server on its own thread. QLocalServer would
  // need a Qt event dispatcher in that thread, and the client's calls block waiting
  // for a reply, so on one thread it would block the server that has to answer it.
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString socketPath = directory.filePath(QStringLiteral("discord-ipc-0"));

  QMutex mutex;
  QByteArray received;
  std::atomic<bool> listening{false};
  std::thread serverThread([&] {
    const QByteArray path = socketPath.toUtf8();
    ::unlink(path.constData());
    const int handle = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (handle < 0) {
      return;
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    ::memcpy(address.sun_path, path.constData(), size_t(path.size()));
    if (::bind(handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
        ::listen(handle, 4) != 0) {
      ::close(handle);
      return;
    }
    listening = true;
    const int connection = ::accept(handle, nullptr, nullptr);
    if (connection < 0) {
      ::close(handle);
      return;
    }
    // Answer every complete frame: the handshake with READY, each command by echoing
    // its nonce back, which is what Discord does. The null activity is the last thing
    // the test sends, so answering it ends the loop and the read that would otherwise
    // block forever.
    QByteArray pending;
    char buffer[4096];
    bool finished = false;
    while (!finished) {
      const ssize_t count = ::read(connection, buffer, sizeof(buffer));
      if (count <= 0) {
        break;
      }
      pending.append(buffer, static_cast<int>(count));
      bool answered;
      do {
        answered = false;
        if (pending.size() < 8) {
          break;
        }
        const quint32 length =
            qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(pending.constData() + 4));
        if (pending.size() < static_cast<int>(length) + 8) {
          break;
        }
        const QJsonObject object =
            QJsonDocument::fromJson(pending.mid(8, static_cast<int>(length))).object();
        pending.remove(0, static_cast<int>(length) + 8);
        {
          QMutexLocker locker(&mutex);
          received.append(QJsonDocument(object).toJson(QJsonDocument::Compact));
        }
        const QString command = object.value(QStringLiteral("cmd")).toString();
        const QJsonObject sent =
            object.value(QStringLiteral("args")).toObject().value(QStringLiteral("activity")).toObject();
        const QByteArray body =
            command.isEmpty()
                ? QByteArrayLiteral("{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}")
                : QJsonDocument(QJsonObject{
                                    {QStringLiteral("cmd"), command},
                                    {QStringLiteral("nonce"),
                                     object.value(QStringLiteral("nonce")).toString()},
                                })
                      .toJson(QJsonDocument::Compact);
        const QByteArray frame = DiscordPresence::frame(1, body);
        if (::write(connection, frame.constData(), size_t(frame.size())) <= 0) {
          finished = true;
          break;
        }
        if (!command.isEmpty() && sent.isEmpty()) {
          // The clear command, which the test sends last.
          finished = true;
          break;
        }
        answered = true;
      } while (answered);
    }
    ::close(connection);
    ::close(handle);
  });

  for (int waited = 0; !listening && waited < 300; ++waited) {
    QThread::msleep(10);
  }
  QVERIFY(listening);

  DiscordPresence::Client client(QStringLiteral("123456789012345678"),
                                 {QStringLiteral("does-not-exist"), socketPath});
  const QJsonObject activity = DiscordPresence::sessionActivity(
      QStringLiteral("Metroid Dread"), QStringLiteral("Ryujinx"), 1700000000, 1);

  QVERIFY(client.setActivity(activity));
  {
    QMutexLocker locker(&mutex);
    // The handshake named the application, and the command carried the activity.
    QVERIFY(received.contains(QByteArrayLiteral("\"client_id\":\"123456789012345678\"")));
    QVERIFY(received.contains(QByteArrayLiteral("SET_ACTIVITY")));
    QVERIFY(received.contains(QByteArrayLiteral("\"details\":\"Metroid Dread\"")));
  }
  // The second call reuses the connection rather than handshaking again.
  QVERIFY(client.setActivity(activity));
  {
    QMutexLocker locker(&mutex);
    QCOMPARE(received.count(QByteArrayLiteral("client_id")), 1);
  }
  // Clearing the presence sends an explicit null activity.
  QVERIFY(client.setActivity({}));
  {
    QMutexLocker locker(&mutex);
    QVERIFY(received.contains(QByteArrayLiteral("\"activity\":null")));
  }
  serverThread.join();

  // A client with no application id never touches the socket at all.
  DiscordPresence::Client unconfigured(QString{}, {socketPath});
  QVERIFY(!unconfigured.configured());
  QVERIFY(!unconfigured.setActivity(activity));
  // A configured client with no Discord to talk to fails quietly rather than
  // throwing or blocking the recorder.
  DiscordPresence::Client abandoned(QStringLiteral("1"),
                                    {directory.filePath(QStringLiteral("gone"))});
  QVERIFY(!abandoned.setActivity(activity));
}

void CoreTests::sessionRecorderPersistsObservedIntervals() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QSqlDatabase database;
  const QString connection = QStringLiteral("test-observed-intervals");
  QVERIFY(SessionDatabase::open(database, directory.filePath(QStringLiteral("library.sqlite3")),
                                connection));
  qint64 nowMs = 0;
  SessionRecorder recorder(database, [&nowMs] { return nowMs; });
  recorder.setFlushIntervalMs(1);
  const SessionMatch match{.pid = 88,
                           .procStart = 800,
                           .emulator = QStringLiteral("PCSX2"),
                           .rescanSource = {},
                           .gamePath = QStringLiteral("/games/interval.iso")};
  bool unfocused = false;
  const auto focusCheck = [&unfocused](qint64) { return unfocused; };
  recorder.sync({match}, 1000);
  nowMs = 30000;
  recorder.sync({match}, 1030, focusCheck);
  recorder.setPauseUnfocused(true);
  unfocused = true;
  nowMs = 60000;
  recorder.sync({match}, 1060, focusCheck);
  unfocused = false;
  nowMs = 90000;
  recorder.sync({match}, 1090, focusCheck);
  nowMs = 120000;
  recorder.endAll(1120);

  QString key;
  qint64 seconds = 0;
  QString provenance;
  {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT session_key, seconds, provenance FROM play_sessions")));
    QVERIFY(query.next());
    key = query.value(0).toString();
    seconds = query.value(1).toLongLong();
    provenance = query.value(2).toString();
  }
  QCOMPARE(seconds, qint64(90));
  QCOMPARE(provenance, QStringLiteral("observed"));
  const QVector<SessionDatabase::SessionInterval> intervals =
      SessionDatabase::sessionIntervals(database, key);
  QVERIFY(!intervals.isEmpty());
  qint64 billed = 0;
  bool sawPaused = false;
  for (const SessionDatabase::SessionInterval& interval : intervals) {
    billed += interval.billedSeconds;
    sawPaused = sawPaused || interval.kind == QStringLiteral("paused");
  }
  QCOMPARE(billed, seconds);
  QVERIFY(sawPaused);
  QVERIFY(SessionDatabase::deleteSession(database, key));
  QVERIFY(SessionDatabase::sessionIntervals(database, key).isEmpty());
  database.close();
  database = {};
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::sessionRecorderPausesWhileUnfocused() {
  const QString connection = QStringLiteral("test-recorder-pause");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));

    qint64 nowMs = 0;
    SessionRecorder recorder(database, [&nowMs] { return nowMs; });
    recorder.setFlushIntervalMs(1);
    const SessionMatch match{.pid = 77,
                             .procStart = 700,
                             .emulator = QStringLiteral("Ryujinx"),
                             .rescanSource = {},
                             .gamePath = QStringLiteral("/games/a.nsp")};
    bool unfocused = false;
    const auto focusCheck = [&unfocused](qint64) { return unfocused; };
    const auto seconds = [&database] {
      QSqlQuery query(database);
      if (!query.exec(QStringLiteral("SELECT seconds FROM play_sessions")) || !query.next())
        return qint64(-1);
      return query.value(0).toLongLong();
    };

    // Ten minutes focused: all of it counts.
    recorder.sync({match}, 1000);
    nowMs = 30000;
    recorder.sync({match}, 1030, focusCheck);
    QCOMPARE(seconds(), qint64(30));

    // Twenty minutes in the background: none of it counts.
    recorder.setPauseUnfocused(true);
    unfocused = true;
    nowMs = 60000;
    recorder.sync({match}, 1060, focusCheck);
    nowMs = 90000;
    recorder.sync({match}, 1090, focusCheck);
    nowMs = 120000;
    recorder.sync({match}, 1120, focusCheck);
    QCOMPARE(seconds(), qint64(30));

    // Focus returns: billing resumes from here, and the paused span is not
    // back-dated onto the total.
    unfocused = false;
    nowMs = 150000;
    recorder.sync({match}, 1150, focusCheck);
    nowMs = 180000;
    recorder.sync({match}, 1180, focusCheck);
    QCOMPARE(seconds(), qint64(90));

    // The switch is what makes the predicate matter: with pause-on-unfocus off,
    // an unfocused window is billed exactly as before.
    unfocused = true;
    recorder.setPauseUnfocused(false);
    nowMs = 210000;
    recorder.sync({match}, 1210, focusCheck);
    QCOMPARE(seconds(), qint64(120));
    recorder.setPauseUnfocused(true);
    nowMs = 240000;
    recorder.sync({match}, 1240, focusCheck);
    QCOMPARE(seconds(), qint64(120));
    // Without a compositor there is no predicate, so nothing pauses.
    nowMs = 270000;
    recorder.sync({match}, 1270);
    QCOMPARE(seconds(), qint64(150));

    // Closing records the total that was actually billed, including the last span
    // because the final poll saw the game playing.
    nowMs = 300000;
    recorder.endAll(1330);
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT ended_at, seconds FROM play_sessions")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toLongLong(), qint64(1330));
    QCOMPARE(query.value(1).toLongLong(), qint64(180));
    database.close();
    database = {};
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::deletingHistoryDoesNotSuppressLaterPlaytime() {
  // The recorded-time watermark is an absolute total, so a deletion that left it alone
  // would sit above the recorded total and the credit max(0, tracked - watermark) would
  // then show none of the play that happened afterwards. That would make a game's
  // playtime permanently and invisibly wrong the first time anyone cleared its history,
  // so both the single-session and clear-all paths are pinned here.
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-delete-watermark");
  const QString game = QStringLiteral("/games/cleared.nsp");
  const auto addSession = [&](qint64 startedAt, qint64 seconds) {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 id = SessionDatabase::beginSession(database, game, "Ryujinx", startedAt, 5, 5);
    QVERIFY(id > 0);
    QVERIFY(SessionDatabase::endSession(database, id, startedAt + seconds, seconds));
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  };
  {
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 3600);
    QCOMPARE(store.displaySeconds(game, 3600), qint64(3600));
  }
  addSession(1000, 600);
  {
    // The emulator wrote its counter on exit: 3600 + 600.
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 4200);
    QCOMPARE(store.displaySeconds(game, 4200), qint64(4200));
  }
  // Delete that one session, the way the Play History view does.
  {
    PlaySessionStore store(path);
    QString key;
    {
      QSqlDatabase database;
      QVERIFY(SessionDatabase::open(database, path, connection));
      QSqlQuery query(database);
      QVERIFY(query.exec(QStringLiteral("SELECT session_key FROM play_sessions")));
      QVERIFY(query.next());
      key = query.value(0).toString();
      database.close();
      database = {};
      QSqlDatabase::removeDatabase(connection);
    }
    QVERIFY(store.deleteSession(key, {game}));
    QVERIFY(store.historyForPaths({game}, 8).isEmpty());
    // The total falls back to the imported figure, which is all that is left.
    QCOMPARE(store.displaySeconds(game, 4200), qint64(4200));
  }
  // 900 seconds of new play. The emulator counter has not moved yet, so this play is
  // only visible through the watermark credit, which is exactly what the deletion used
  // to break: the truth is 4200 + 900.
  addSession(5000, 900);
  {
    PlaySessionStore store(path);
    QCOMPARE(store.displaySeconds(game, 4200), qint64(5100));
  }
  {
    // Once the emulator writes its own counter the same figure must hold, and it must
    // never exceed the truth.
    PlaySessionStore store(path);
    store.observeImportedPlaytime(game, 5100);
    QCOMPARE(store.displaySeconds(game, 5100), qint64(5100));
  }
  // The clear-all path behaves the same way. Two sessions were recorded since the last
  // delete (the 900 s and this 300 s one).
  addSession(9000, 300);
  {
    PlaySessionStore store(path);
    QCOMPARE(store.deleteHistoryForPaths({game}), 2);
    QCOMPARE(store.historyForPaths({game}, 8).size(), 0);
  }
  addSession(20000, 600);
  {
    PlaySessionStore store(path);
    QCOMPARE(store.displaySeconds(game, 5100), qint64(5700));
  }
  // Deleting everything, repeatedly, must never push the watermark negative: a negative
  // figure would claim time was observed that never was.
  {
    PlaySessionStore store(path);
    store.deleteHistoryForPaths({game});
    store.deleteHistoryForPaths({game});
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT observed_seconds FROM play_baselines")));
    QVERIFY(query.next());
    QVERIFY(query.value(0).toLongLong() >= 0);
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  // A game whose counter never moves and whose history is cleared still shows the play
  // recorded after the clear, rather than the stale imported figure for ever.
  addSession(30000, 120);
  {
    PlaySessionStore store(path);
    QCOMPARE(store.displaySeconds(game, 5100), qint64(5220));
  }
}

void CoreTests::aNewGameInTheSameProcessDoesNotInheritThePendingStop() {
  // An emulator can load a different game inside the same process from its own file
  // picker, which the recorder supports by closing the old session and opening a new
  // one on the same pid and procfs start time. A pending stop keyed on the process
  // alone would hand the new game the previous game's stop state, offering the player a
  // force stop nobody asked for. The stand-in ignores SIGTERM so it is still running
  // when the second game appears, which is the case the defect needs.
  QTemporaryDir temp;
  const auto path = temp.filePath(QStringLiteral("library.sqlite3"));
  const QString connection = QStringLiteral("test-stop-identity");
  const QString first = QStringLiteral("/games/first.nsp");
  const QString second = QStringLiteral("/games/second.nsp");
  QProcess standIn;
  // A real process with a real identity that survives SIGTERM, which is what the defect
  // needs: the session must still be alive when the second game appears. Its binary
  // name is irrelevant here, because the session row is recorded directly and the
  // identity check only compares the pid and the procfs start time.
  standIn.start(QStringLiteral("/bin/sh"),
                {QStringLiteral("-c"), QStringLiteral("trap '' TERM; sleep 120")});
  QVERIFY(standIn.waitForStarted(5000));
  const qint64 pid = standIn.processId();
  qint64 procStart = -1;
  QTRY_VERIFY(([&] {
    for (const auto& process : ProcFs::listProcesses())
      if (process.pid == pid) procStart = process.procStart;
    return procStart > 0;
  })());
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const qint64 id = SessionDatabase::beginSession(database, first, "Ryujinx", 1000, pid, procStart);
    QVERIFY(id > 0);
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  PlaySessionStore store(path);
  // A real stop of a real process: this is what puts a pending stop in the bookkeeping.
  QVERIFY2(store.stopSession(pid, procStart), "the recorded process could not be stopped");
  // The stop is now pending for the first game.
  store.refreshNowPlaying();
  bool sawFirstStopping = false;
  for (const QVariant& row : store.nowPlaying()) {
    const QVariantMap map = row.toMap();
    if (map.value(QStringLiteral("path")).toString() == first) {
      sawFirstStopping = map.value(QStringLiteral("stopping")).toBool();
    }
  }
  QVERIFY2(sawFirstStopping, "the first game was not reported as stopping after the stop");
  // The same process now loads a second game, exactly as the recorder does.
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, path, connection));
    const QVector<SessionDatabase::SessionRow> open = SessionDatabase::openSessions(database);
    QCOMPARE(open.size(), 1);
    QCOMPARE(open.first().pid, pid);
    QCOMPARE(open.first().procStart, procStart);
    QVERIFY(SessionDatabase::endSession(database, open.first().id, 2000, 60));
    const qint64 id = SessionDatabase::beginSession(database, second, "Ryujinx", 2000, pid, procStart);
    QVERIFY(id > 0);
    database.close();
    database = {};
    QSqlDatabase::removeDatabase(connection);
  }
  store.refreshNowPlaying();
  bool sawSecond = false;
  bool sawFirstAgain = false;
  for (const QVariant& row : store.nowPlaying()) {
    const QVariantMap map = row.toMap();
    const QString rowPath = map.value(QStringLiteral("path")).toString();
    if (rowPath == second) {
      sawSecond = true;
      QVERIFY2(!map.value(QStringLiteral("stopping")).toBool(),
               "a new game in the same process inherited the previous game's stop");
      QVERIFY2(!map.value(QStringLiteral("forceReady")).toBool(),
               "a new game in the same process was offered a force stop nobody requested");
    }
    if (rowPath == first) {
      sawFirstAgain = true;
    }
  }
  QVERIFY2(sawSecond, "the second game was not listed at all");
  QVERIFY(!sawFirstAgain);
  standIn.kill();
  standIn.waitForFinished(3000);
}

void CoreTests::pendingClosesAreBoundedUnderAStorageFailure() {
  // A storage failure that never clears must not queue one entry per session for the
  // life of the daemon, with every poll retrying all of them. The queue is bounded; the
  // rows themselves keep whatever was last flushed.
  QSqlDatabase database;
  QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), "test-pending-bound"));
  // Refuse every close so nothing can be removed from the queue.
  {
    QSqlQuery trigger(database);
    QVERIFY(trigger.exec(QStringLiteral(
        "CREATE TRIGGER deny_close BEFORE UPDATE ON play_sessions BEGIN SELECT RAISE(ABORT, 'no'); "
        "END")));
  }
  qint64 nowMs = 0;
  SessionRecorder recorder(database, [&nowMs] { return nowMs; });
  recorder.setFlushIntervalMs(1);
  const int sessions = 200;
  for (int index = 0; index < sessions; ++index) {
    SessionMatch match;
    match.pid = 5000 + index;
    match.procStart = 9000 + index;
    match.gamePath = QStringLiteral("/games/bounded-%1.nsp").arg(index);
    match.emulator = QStringLiteral("Ryujinx");
    nowMs = index * 10000;
    recorder.sync({match}, 1000 + index);
    // The game exits: the close is attempted, denied, and queued.
    nowMs += 5000;
    recorder.sync({}, 2000 + index);
  }
  qInfo() << "queued closes after" << sessions << "sessions:" << recorder.pendingCloseCount();
  QVERIFY2(recorder.pendingCloseCount() <= 64,
           qPrintable(QStringLiteral("pending closes grew to %1").arg(recorder.pendingCloseCount())));
  QVERIFY(recorder.takeStorageFailure());
  // A queue that clears once storage recovers still works.
  {
    QSqlQuery dropTrigger(database);
    QVERIFY(dropTrigger.exec(QStringLiteral("DROP TRIGGER deny_close")));
  }
  nowMs += 100000;
  recorder.sync({}, 99999);
  QCOMPARE(recorder.pendingCloseCount(), 0);
  database.close();
  database = {};
  QSqlDatabase::removeDatabase("test-pending-bound");
}

void CoreTests::sessionInsertFailureDoesNotLoseTheSession() {
  // A session whose first insert was refused used to be dropped on the spot: no row, no
  // queued write, nothing that remembered the game had been played at all. Closes were
  // queued and retried, inserts were not, so a lasting write failure (a full disk, a
  // read-only database) cost the entire session while a session that already had a row
  // survived on whatever was last flushed. The session is now tracked in memory with its
  // original start and written once storage accepts writes.
  const QString connection = QStringLiteral("test-insert-failure");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));
    {
      QSqlQuery trigger(database);
      QVERIFY(trigger.exec(QStringLiteral(
          "CREATE TRIGGER deny_insert BEFORE INSERT ON play_sessions BEGIN "
          "SELECT RAISE(ABORT, 'test storage failure'); END")));
    }
    qint64 nowMs = 0;
    SessionRecorder recorder(database, [&nowMs] { return nowMs; });
    recorder.setFlushIntervalMs(1);
    const SessionMatch match{.pid = 20,
                             .procStart = 200,
                             .emulator = QStringLiteral("Ryujinx"),
                             .gamePath = QStringLiteral("/games/insert-failure.nsp")};
    // The game starts while every insert is refused.
    recorder.sync({match}, 1000);
    QVERIFY(recorder.takeStorageFailure());
    QCOMPARE(recorder.activeCount(), 1);
    nowMs = 30000;
    recorder.sync({match}, 1030);
    QVERIFY(recorder.takeStorageFailure());
    QCOMPARE(recorder.activeCount(), 1);
    // The game exits before storage recovers. Its time still has to be recorded.
    nowMs = 60000;
    recorder.sync({}, 1060);
    QVERIFY(recorder.takeStorageFailure());
    QCOMPARE(recorder.activeCount(), 0);
    QCOMPARE(recorder.pendingCloseCount(), 1);
    {
      QSqlQuery dropTrigger(database);
      QVERIFY(dropTrigger.exec(QStringLiteral("DROP TRIGGER deny_insert")));
    }
    nowMs = 90000;
    recorder.sync({}, 1090);
    QVERIFY(!recorder.takeStorageFailure());
    QCOMPARE(recorder.pendingCloseCount(), 0);
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral(
        "SELECT game_path, source, started_at, ended_at, seconds FROM play_sessions")));
    QVERIFY2(query.next(), "the session that could not be inserted was lost");
    QCOMPARE(query.value(0).toString(), QStringLiteral("/games/insert-failure.nsp"));
    QCOMPARE(query.value(1).toString(), QStringLiteral("Ryujinx"));
    QCOMPARE(query.value(2).toLongLong(), 1000);
    QCOMPARE(query.value(3).toLongLong(), 1060);
    QCOMPARE(query.value(4).toLongLong(), 60);
    QVERIFY2(!query.next(), "the recovered session was written more than once");
  }
  QSqlDatabase::removeDatabase(connection);
}

void CoreTests::sessionInsertFailureWithABackwardClockStillRecordsPlaytime() {
  // Play time is billed from a monotonic clock, but a session's start and end are wall
  // clock values, and the wall clock can step backwards (a resume from suspend, an NTP
  // correction). A recovered session then has an end earlier than its start: refusing it
  // would drop real play and leave the entry retrying and notifying for the rest of the
  // daemon's life, so the end is clamped to the start and the play is kept.
  const QString connection = QStringLiteral("test-insert-failure-backward-clock");
  {
    QSqlDatabase database;
    QVERIFY(SessionDatabase::open(database, QStringLiteral(":memory:"), connection));
    {
      QSqlQuery trigger(database);
      QVERIFY(trigger.exec(QStringLiteral(
          "CREATE TRIGGER deny_insert BEFORE INSERT ON play_sessions BEGIN "
          "SELECT RAISE(ABORT, 'test storage failure'); END")));
    }
    qint64 nowMs = 0;
    SessionRecorder recorder(database, [&nowMs] { return nowMs; });
    recorder.setFlushIntervalMs(1);
    const SessionMatch match{.pid = 30,
                             .procStart = 300,
                             .emulator = QStringLiteral("Ryujinx"),
                             .gamePath = QStringLiteral("/games/backward-clock.nsp")};
    recorder.sync({match}, 1000);
    // The game exits after sixty seconds of play, but the wall clock moved back the same
    // sixty seconds while it ran.
    nowMs = 60000;
    recorder.sync({}, 940);
    QCOMPARE(recorder.activeCount(), 0);
    QCOMPARE(recorder.pendingCloseCount(), 1);
    {
      QSqlQuery dropTrigger(database);
      QVERIFY(dropTrigger.exec(QStringLiteral("DROP TRIGGER deny_insert")));
    }
    nowMs = 90000;
    recorder.sync({}, 1200);
    QCOMPARE(recorder.pendingCloseCount(), 0);
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT started_at, ended_at, seconds FROM play_sessions")));
    QVERIFY2(query.next(), "play across a backwards clock step was lost");
    QCOMPARE(query.value(0).toLongLong(), 1000);
    QCOMPARE(query.value(1).toLongLong(), 1000);
    QCOMPARE(query.value(2).toLongLong(), 60);
  }
  QSqlDatabase::removeDatabase(connection);
}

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

QTEST_MAIN(CoreTests)
#include "CoreTests.moc"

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
  QCOMPARE(source.artworkRows.size(), 1500);
  const bool favorite = home.suggestions().first().toMap().value("favorite").toBool();
  source.artworkRows.clear();
  QSignalSpy changed(&home, &HomeModel::changed);
  mock.toggleFavorite(10);
  QTRY_VERIFY(!changed.isEmpty());
  QCOMPARE(source.artworkRows, QSet<int>{10});
  QCOMPARE(home.suggestions().first().toMap().value("favorite").toBool(), !favorite);

  // Queue actions must see changes received while the Home page is closed.
  home.setActive(false);
  source.artworkRows.clear();
  mock.toggleFavorite(10);
  QVERIFY(home.enqueue("Demo", "", "demo-10"));
  QCOMPARE(source.artworkRows, QSet<int>{10});
  QCOMPARE(home.queue().first().toMap().value("favorite").toBool(), favorite);
  games.setSourceEnabled("Demo", false);
  QVERIFY(!home.enqueue("Demo", "", "demo-11"));
  home.refresh();
  for (const auto& value : home.queue()) QVERIFY(!value.toMap().value("available").toBool());
  games.setSourceEnabled("Demo", true);
  source.artworkRows.clear();
  home.refresh();
  QCOMPARE(source.artworkRows.size(), 1500);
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
  QVERIFY(!fresh.trackPlaySessions());
  fresh.setTrackPlaySessions(true);
  AppSettings enabled(path);
  QVERIFY(enabled.trackPlaySessions());
  enabled.setTrackPlaySessions(false);
  AppSettings disabled(path);
  QVERIFY(!disabled.trackPlaySessions());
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
             {QStringLiteral("-c"), QStringLiteral("trap '' TERM; printf 'ready\\n'; sleep 20")});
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
  QVERIFY(store.stopSession(pid, procStart));
  QCOMPARE(store.nowPlaying().first().toMap().value(QStringLiteral("stopping")).toBool(), true);
  // The grace period passes with the game still alive, so the view can offer the
  // forced stop instead of pretending the game exited.
  QTest::qWait(9000);
  store.refreshNowPlaying();
  QCOMPARE(store.nowPlaying().first().toMap().value(QStringLiteral("forceReady")).toBool(), true);
  QVERIFY(game.state() != QProcess::NotRunning);

  QVERIFY(store.forceStopSession(pid, procStart));
  QVERIFY(game.waitForFinished(5000));
  store.refreshNowPlaying();
  QVERIFY(store.nowPlaying().isEmpty());
}
