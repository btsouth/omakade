#include "CoreTests.h"
#include "CoreTestSupport.h"

#include <QMetaMethod>

using namespace CoreTestSupport;

namespace CoreTestSupport {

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

QByteArray manifest(const QByteArray& appId, const QByteArray& name,
                    const QByteArray& installDirectory) {
  return "\"AppState\"\n{\n\"appid\" \"" + appId + "\"\n\"name\" \"" + name +
         "\"\n\"StateFlags\" \"4\"\n\"installdir\" \"" + installDirectory + "\"\n}\n";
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

QByteArray paramSfo(const QString& title, const QString& titleId, const QString& category,
                    const QString& savedataDirectory, quint16 stringFormat) {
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

} // namespace CoreTestSupport

namespace {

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

} // namespace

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

  // Incremental row insertion/removal on a PC-only library (no console portals) must still
  // refresh the 50-game Recent cutoff accurately.
  auto* inserted = new QStandardItem(QStringLiteral("Game 60"));
  inserted->setData(QStringLiteral("Game 60"), GameRoles::Title);
  inserted->setData(QStringLiteral("Steam"), GameRoles::Source);
  inserted->setData(QStringLiteral("game-60"), GameRoles::AppId);
  inserted->setData(true, GameRoles::Installed);
  inserted->setData(true, GameRoles::Recent);
  inserted->setData(qint64(9500), GameRoles::LastPlayed);
  games.appendRow(inserted);
  QCOMPARE(library.rowCount(), 50);
  QCOMPARE(appId(0), QStringLiteral("game-60"));
  QCOMPARE(appId(49), QStringLiteral("game-12"));

  games.removeRow(games.rowCount() - 1);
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
  const QList<LaunchCommand> silentBoth =
      SteamLauncher::steamCommands(launch, QStringLiteral("/usr/bin/steam"), true, true);
  QCOMPARE(silentBoth.size(), 2);
  QCOMPARE(silentBoth.at(0).program, QStringLiteral("/usr/bin/steam"));
  QCOMPARE(silentBoth.at(0).arguments,
           (QStringList{QStringLiteral("-silent"), QStringLiteral("steam://rungameid/440")}));
  QCOMPARE(silentBoth.at(1).program, QStringLiteral("flatpak"));
  QCOMPARE(silentBoth.at(1).arguments,
           (QStringList{QStringLiteral("run"), QStringLiteral("com.valvesoftware.Steam"),
                        QStringLiteral("-silent"), QStringLiteral("steam://rungameid/440")}));
  // Manage and install intentionally surface the Steam window and omit -silent.
  const QUrl manage = SteamLauncher::manageUrl(QStringLiteral("440"));
  const QList<LaunchCommand> both =
      SteamLauncher::steamCommands(manage, QStringLiteral("/usr/bin/steam"), true);
  QCOMPARE(both.size(), 2);
  QCOMPARE(both.at(0).program, QStringLiteral("/usr/bin/steam"));
  QCOMPARE(both.at(0).arguments, QStringList{QStringLiteral("steam://nav/games/details/440")});
  QCOMPARE(both.at(1).program, QStringLiteral("flatpak"));
  QCOMPARE(both.at(1).arguments,
           (QStringList{QStringLiteral("run"), QStringLiteral("com.valvesoftware.Steam"),
                        QStringLiteral("steam://nav/games/details/440")}));
  const QList<LaunchCommand> nativeOnly =
      SteamLauncher::steamCommands(launch, QStringLiteral("/usr/bin/steam"), false, true);
  QCOMPARE(nativeOnly.size(), 1);
  QCOMPARE(nativeOnly.at(0).program, QStringLiteral("/usr/bin/steam"));
  QCOMPARE(nativeOnly.at(0).arguments,
           (QStringList{QStringLiteral("-silent"), QStringLiteral("steam://rungameid/440")}));
  const QList<LaunchCommand> flatpakOnly =
      SteamLauncher::steamCommands(launch, QString{}, true, true);
  QCOMPARE(flatpakOnly.size(), 1);
  QCOMPARE(flatpakOnly.at(0).program, QStringLiteral("flatpak"));
  QCOMPARE(flatpakOnly.at(0).arguments,
           (QStringList{QStringLiteral("run"), QStringLiteral("com.valvesoftware.Steam"),
                        QStringLiteral("-silent"), QStringLiteral("steam://rungameid/440")}));
  QVERIFY(SteamLauncher::steamCommands(launch, QString{}, false, true).isEmpty());
  QVERIFY(SteamLauncher::steamCommands(QUrl(QStringLiteral("https://example.com")),
                                       QStringLiteral("/usr/bin/steam"), true, true)
              .isEmpty());
  QVERIFY(
      SteamLauncher::steamCommands(QUrl{}, QStringLiteral("/usr/bin/steam"), true, true).isEmpty());

  // Launching a Steam game passes -silent; Manage and Install open the Steam client UI.
  QTemporaryDir fakeBin;
  QVERIFY(fakeBin.isValid());
  const QString recorded = fakeBin.filePath(QStringLiteral("args.txt"));
  const QString fakeSteam = fakeBin.filePath(QStringLiteral("steam"));
  writeFile(fakeSteam, QStringLiteral("#!/bin/sh\n"
                                      "printf '%s\\n' \"$*\" > \"%1.part\"\n"
                                      "mv \"%1.part\" \"%1\"\n")
                           .arg(recorded)
                           .toUtf8());
  QVERIFY(QFile::setPermissions(fakeSteam, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  const auto path = redirectPath(fakeBin.path() + QLatin1Char(':') + qEnvironmentVariable("PATH"));
  const auto readRecorded = [&]() -> QString {
    QFile file(recorded);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString{};
  };
  GameLauncher gameLauncher;
  QVERIFY(gameLauncher.launch(QStringLiteral("Steam"), QStringLiteral("440")));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recorded), 5000);
  QCOMPARE(readRecorded(), QStringLiteral("-silent steam://rungameid/440"));
  QVERIFY(QFile::remove(recorded));

  SteamLauncher steamLauncher;
  QVERIFY(steamLauncher.launch(QStringLiteral("440")));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recorded), 5000);
  QCOMPARE(readRecorded(), QStringLiteral("-silent steam://rungameid/440"));
  QVERIFY(QFile::remove(recorded));

  QVERIFY(gameLauncher.manage(QStringLiteral("Steam"), QStringLiteral("440")));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recorded), 5000);
  QCOMPARE(readRecorded(), QStringLiteral("steam://nav/games/details/440"));
  QVERIFY(QFile::remove(recorded));

  QVERIFY(gameLauncher.install(QStringLiteral("Steam"), QStringLiteral("440")));
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recorded), 5000);
  QCOMPARE(readRecorded(), QStringLiteral("steam://install/440"));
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
  future.insert("version", 4);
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

int main(int argc, char** argv) {
  QGuiApplication application(argc, argv);
  application.setAttribute(Qt::AA_Use96Dpi, true);
  CoreTests tests;
  QTEST_SET_MAIN_SOURCE_PATH
  // Direct runs still accept the full Qt Test command line.
  if (argc != 2 || !QByteArrayView(argv[1]).startsWith("--test-shard="))
    return QTest::qExec(&tests, argc, argv);

  constexpr int shardCount = 5; // Matches the shard range in tests/CMakeLists.txt.
  bool valid = false;
  const int shard = QByteArrayView(argv[1]).sliced(sizeof("--test-shard=") - 1).toInt(&valid);
  if (!valid || shard < 0 || shard >= shardCount) return 2;

  QStringList arguments{QString::fromLocal8Bit(argv[0])};
  const QMetaObject* meta = tests.metaObject();
  int testIndex = 0;
  for (int index = meta->methodOffset(); index < meta->methodCount(); ++index) {
    const QMetaMethod method = meta->method(index);
    const QByteArray name = method.name();
    if (method.methodType() != QMetaMethod::Slot || method.parameterCount() != 0 ||
        name.endsWith("_data") || name == "init" || name == "cleanup" ||
        name == "initTestCase" || name == "cleanupTestCase") continue;
    if (testIndex++ % shardCount == shard) arguments.append(QString::fromLatin1(name));
  }
  return QTest::qExec(&tests, arguments);
}
