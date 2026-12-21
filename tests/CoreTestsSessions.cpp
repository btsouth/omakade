#include "CoreTests.h"
#include "CoreTestSupport.h"
#include "app/OmarchyGamingSetup.h"
#include "tracking/LauncherInstalls.h"
#include "tracking/LiveSessions.h"

using namespace CoreTestSupport;

namespace {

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

} // namespace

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

namespace {
QStringList foldersFor(const QVector<RomFolder>& folders, const QString& system) {
  QStringList paths;
  for (const RomFolder& folder : folders) {
    if (!folder.loose && folder.system == system) {
      paths.append(RomFolderScanner::canonicalPath(folder.path));
    }
  }
  return paths;
}

QStringList scannedFiles(const RetroArchScanResult& result) {
  QStringList files;
  for (const RetroArchGameRecord& game : result.games) {
    files.append(QFileInfo(game.contentPath).fileName() + QLatin1Char('|') + game.system);
  }
  files.sort();
  return files;
}
} // namespace

void CoreTests::omarchyRomFolderIsFoundOnceWithItsConsoles() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString home = directory.path() + QStringLiteral("/home");
  const QString roms = home + QStringLiteral("/Games/roms");
  writeFile(roms + QStringLiteral("/snes/Chrono Trigger (USA).sfc"), "sfc");
  writeFile(roms + QStringLiteral("/gba/Metroid Fusion.gba"), "gba");
  writeFile(roms + QStringLiteral("/gc/Pikmin.rvz"), "rvz");
  writeFile(roms + QStringLiteral("/notaconsole/Readme.sfc"), "sfc");
  writeFile(roms + QStringLiteral("/x.sfc"), "sfc");
  // The same folder through a second root must not double the games.
  QVERIFY(QDir().mkpath(home + QStringLiteral("/Emulation")));
  QVERIFY(QFile::link(roms, home + QStringLiteral("/Emulation/roms")));
  const QByteArray previousHome = qgetenv("HOME");
  const auto restoreHome = qScopeGuard([&] { qputenv("HOME", previousHome); });
  qputenv("HOME", home.toUtf8());

  const QVector<RomFolder> folders = RomFolderScanner::discoverAutoFolders();
  const QString canonicalRoms = RomFolderScanner::canonicalPath(roms);
  QCOMPARE(foldersFor(folders, QStringLiteral("snes")),
           QStringList{canonicalRoms + QStringLiteral("/snes")});
  QCOMPARE(foldersFor(folders, QStringLiteral("gba")),
           QStringList{canonicalRoms + QStringLiteral("/gba")});
  QVERIFY(foldersFor(folders, QStringLiteral("gamecube")).isEmpty());
  for (const RomFolder& folder : folders) {
    QVERIFY2(!folder.path.endsWith(QStringLiteral("/notaconsole")), qPrintable(folder.path));
  }

  const RetroArchScanResult scanned = RomFolderScanner::scan(folders);
  QCOMPARE(scannedFiles(scanned),
           (QStringList{QStringLiteral("Chrono Trigger (USA).sfc|Nintendo - Super Nintendo Entertainment System"),
                        QStringLiteral("Metroid Fusion.gba|Nintendo - Game Boy Advance"),
                        QStringLiteral("x.sfc|Nintendo - Super Nintendo Entertainment System")}));

  // GameCube games stay with Dolphin, which finds the folder once.
  const DolphinScanResult dolphin = DolphinScanner::scan({}, {}, true);
  QCOMPARE(dolphin.folders.size(), 1);
  QCOMPARE(RomFolderScanner::canonicalPath(dolphin.folders.first()),
           canonicalRoms + QStringLiteral("/gc"));
  QCOMPARE(dolphin.games.size(), 1);

  // Kyty looks in Omarchy's ps5 folder.
  QVERIFY(QDir().mkpath(roms + QStringLiteral("/ps5")));
  QVERIFY(KytyScanner::defaultOptions().gameDirectories.contains(roms + QStringLiteral("/ps5")));
}

void CoreTests::omarchyLooseRomsNeedAnExtensionWithOneConsole() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString home = directory.path() + QStringLiteral("/home");
  const QString roms = home + QStringLiteral("/Games/roms");
  for (const QString& name :
       {QStringLiteral("Mario.SFC"), QStringLiteral("Zelda.smc"), QStringLiteral("Pokemon.gb"),
        QStringLiteral("Wario.gbc"), QStringLiteral("Metroid.gba"), QStringLiteral("Contra.nes"),
        QStringLiteral("Goldeneye.z64"), QStringLiteral("Sonic.gen"),
        // Several consoles use these.
        QStringLiteral("Disc.iso"), QStringLiteral("Track.bin"), QStringLiteral("Game.cue"),
        QStringLiteral("Game.chd"), QStringLiteral("Game.m3u"), QStringLiteral("Pack.zip"),
        QStringLiteral("Pack.7z"),
        // No console, or one with its own emulator source, or a README.
        QStringLiteral("notes.txt"), QStringLiteral("README.md"), QStringLiteral("Zelda.nsp")}) {
    writeFile(roms + QLatin1Char('/') + name, "rom");
  }
  writeFile(roms + QStringLiteral("/stuff/Deep.sfc"), "sfc");
  // EmuDeck's roots keep needing a console folder.
  writeFile(home + QStringLiteral("/Emulation/roms/Loose.sfc"), "sfc");
  const QByteArray previousHome = qgetenv("HOME");
  const auto restoreHome = qScopeGuard([&] { qputenv("HOME", previousHome); });
  qputenv("HOME", home.toUtf8());

  QCOMPARE(scannedFiles(RomFolderScanner::scan(RomFolderScanner::discoverAutoFolders())),
           (QStringList{QStringLiteral("Contra.nes|Nintendo - Nintendo Entertainment System"),
                        QStringLiteral("Goldeneye.z64|Nintendo - Nintendo 64"),
                        QStringLiteral("Mario.SFC|Nintendo - Super Nintendo Entertainment System"),
                        QStringLiteral("Metroid.gba|Nintendo - Game Boy Advance"),
                        QStringLiteral("Pokemon.gb|Nintendo - Game Boy"),
                        QStringLiteral("Sonic.gen|Sega - Mega Drive - Genesis"),
                        QStringLiteral("Wario.gbc|Nintendo - Game Boy Color"),
                        QStringLiteral("Zelda.smc|Nintendo - Super Nintendo Entertainment System")}));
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

void CoreTests::liveSessionsDecoupledFromRecording() {
  QTemporaryDir temp;
  const QString dbPath = temp.filePath("library.sqlite3");
  const QString journalPath = dbPath + QStringLiteral(".journal");
  const QString snapshotPath = temp.filePath("runtime/live-sessions.json");

  // Capture our own live PID + procfs start time so ProcFs::processAlive succeeds cleanly.
  const qint64 selfPid = QCoreApplication::applicationPid();
  qint64 selfStart = -1;
  {
    QFile stat(QStringLiteral("/proc/%1/stat").arg(selfPid));
    QVERIFY(stat.open(QIODevice::ReadOnly));
    const QByteArray raw = stat.readAll();
    const QList<QByteArray> fields = raw.mid(raw.lastIndexOf(')') + 2).simplified().split(' ');
    QVERIFY(fields.size() >= 20);
    selfStart = fields.at(19).toLongLong();
    QVERIFY(selfStart >= 0);
  }

  // Track a live game purely in memory + runtime snapshot without touching SQLite or the journal.
  qint64 nowMs = 0;
  LiveSessions::Tracker tracker([&nowMs] { return nowMs; });
  LiveSessions::Store store(snapshotPath);
  const SessionMatch match{.pid = selfPid,
                           .procStart = selfStart,
                           .emulator = QStringLiteral("RetroArch"),
                           .gamePath = QStringLiteral("/roms/snes/SuperMetroid.sfc")};
  const auto entries = tracker.sync(
      {match}, 1000,
      [](const QString&, const QString&) { return QStringLiteral("Super Metroid"); });
  QCOMPARE(entries.size(), 1);
  store.setEntries(entries, 1000);
  QVERIFY(QFileInfo::exists(snapshotPath));

  // With history recording off, zero rows exist in play_sessions and zero journal bytes exist,
  // yet PlaySessionStore still surfaces Now Playing from the authoritative live snapshot.
  PlaySessionStore uiStore(dbPath);
  uiStore.setEnabled(false);
  uiStore.setLiveSnapshotPath(snapshotPath, false);
  QCOMPARE(uiStore.nowPlaying().size(), 1);
  const QVariantMap active = uiStore.nowPlaying().first().toMap();
  QCOMPARE(active.value(QStringLiteral("name")).toString(), QStringLiteral("Super Metroid"));
  QCOMPARE(active.value(QStringLiteral("source")).toString(), QStringLiteral("RetroArch"));
  QCOMPARE(active.value(QStringLiteral("stoppable")).toBool(), true);
  QVERIFY(!QFileInfo::exists(journalPath));
  QCOMPARE(uiStore.historyForPaths({match.gamePath}).size(), 0);

  // Deleting recorded history never drops a live running game from Now Playing.
  QCOMPARE(uiStore.deleteHistoryForPaths({match.gamePath}), 0);
  uiStore.refreshNowPlaying();
  QCOMPARE(uiStore.nowPlaying().size(), 1);

  // When the game exits, clearing the live store removes the snapshot and clears Now Playing.
  nowMs = 5000;
  const auto empty = tracker.sync({}, 1005);
  QVERIFY(empty.isEmpty());
  store.setEntries(empty, 1005);
  QVERIFY(!QFileInfo::exists(snapshotPath));
  uiStore.refreshNowPlaying();
  QCOMPARE(uiStore.nowPlaying().size(), 0);

  // Title-matched entry promoted in place when a verified process start time arrives
  // (e.g. Dolphin matching by window title then by heartbeat) keeps startedAt and elapsed
  // time and never produces a duplicate entry.
  nowMs = 10000;
  const SessionMatch titleMatch{.pid = selfPid,
                                .procStart = -1,
                                .emulator = QStringLiteral("Dolphin"),
                                .gamePath = QStringLiteral("/roms/gc/MetroidPrime.rvz")};
  const auto t1 = tracker.sync(
      {titleMatch}, 2000,
      [](const QString&, const QString&) { return QStringLiteral("Metroid Prime"); });
  QCOMPARE(t1.size(), 1);
  QCOMPARE(t1.first().startedAt, 2000);
  QCOMPARE(t1.first().fromWindowTitle, true);

  nowMs = 25000;
  const SessionMatch verifiedMatch{.pid = selfPid,
                                   .procStart = selfStart,
                                   .emulator = QStringLiteral("Dolphin"),
                                   .gamePath = QStringLiteral("/roms/gc/MetroidPrime.rvz")};
  const auto t2 = tracker.sync(
      {verifiedMatch}, 2015,
      [](const QString&, const QString&) { return QStringLiteral("Metroid Prime"); });
  QCOMPARE(t2.size(), 1);
  QCOMPARE(t2.first().startedAt, 2000);
  QCOMPARE(t2.first().elapsedSeconds, 15);
  QCOMPARE(t2.first().procStart, selfStart);
  QCOMPARE(t2.first().fromWindowTitle, false);
}

void CoreTests::gamingSetupInstallerValidationAndState() {
  QTemporaryDir temp;
  const QString omarchyDir = temp.filePath("omarchy");
  const QString binDir = omarchyDir + QStringLiteral("/bin");
  const QString pacmanDir = temp.filePath("pacman-local");
  const QString statePath = temp.filePath("state/omakade/gaming-setup.json");
  QVERIFY(QDir().mkpath(binDir));
  QVERIFY(QDir().mkpath(pacmanDir + QStringLiteral("/steam-1.0.0-1")));
  QVERIFY(QDir().mkpath(pacmanDir + QStringLiteral("/xpadneo-dkms-0.9-1")));

  auto makeExec = [&](const QString& name) {
    const QString path = binDir + QLatin1Char('/') + name;
    writeFile(path, "#!/bin/sh\nexit 0\n");
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                    QFileDevice::ExeOwner);
  };
  makeExec(QStringLiteral("omarchy-launch-floating-terminal-with-presentation"));
  makeExec(QStringLiteral("omarchy-install-gaming-tools"));
  makeExec(QStringLiteral("omarchy-install-gaming-xbox-controllers"));
  makeExec(QStringLiteral("omarchy-install-gaming-steam"));
  makeExec(QStringLiteral("omarchy-install-gaming-epic"));

  QString launchedProgram;
  QStringList launchedArgs;
  QProcessEnvironment launchedEnv;
  int highlightRefreshes = 0;

  OmarchyGamingSetup::Environment env;
  env.onOmarchy = true;
  env.freshInstall = true;
  env.allowBanner = true;
  env.isX86 = false; // ARM64 should hide x86-only installers such as Epic.
  env.statePath = statePath;
  env.omarchyPath = omarchyDir;
  env.pacmanLocalDir = pacmanDir;
  env.homeDir = temp.path();
  env.findExecutable = [](const QString&) { return QString{}; };
  env.startDetached = [&](const QString& program, const QStringList& args,
                          const QProcessEnvironment& childEnv) {
    launchedProgram = program;
    launchedArgs = args;
    launchedEnv = childEnv;
    return true;
  };
  env.onRefreshHighlights = [&] { ++highlightRefreshes; };

  OmarchyGamingSetup setup(env);
  QVERIFY(setup.showBanner());
  QVERIFY(setup.xboxDriverInstalled());
  QVERIFY(highlightRefreshes >= 1);

  // Unknown and x86-only installers must be refused.
  QVERIFY(!setup.launchInstaller(QStringLiteral("../evil")));
  QVERIFY(!setup.launchInstaller(QStringLiteral("epic")));

  // Valid installer launches via fixed argv and injects OMARCHY_PATH.
  QVERIFY(setup.launchInstaller(QStringLiteral("gaming-tools")));
  QVERIFY(launchedProgram.endsWith(QStringLiteral("omarchy-launch-floating-terminal-with-presentation")));
  QCOMPARE(launchedArgs.size(), 1);
  QVERIFY(launchedArgs.first().endsWith(QStringLiteral("omarchy-install-gaming-tools")));
  QVERIFY(!launchedEnv.value(QStringLiteral("OMARCHY_PATH")).isEmpty());

  // Dismissing persists machine-local state across restarts.
  setup.dismissBanner();
  QVERIFY(!setup.showBanner());
  OmarchyGamingSetup reloaded(env);
  QVERIFY(!reloaded.showBanner());

  // Upgraders (freshInstall = false) never see the banner automatically.
  env.freshInstall = false;
  env.statePath = temp.filePath("state/omakade/other-setup.json");
  OmarchyGamingSetup upgrader(env);
  QVERIFY(!upgrader.showBanner());
}

void CoreTests::launcherPrefixExtractionAndMigration() {
  QTemporaryDir temp;

  // 1. Heroic GamesConfig/<appId>.json winePrefix extraction + SQLite persistence.
  const QString heroicRoot = temp.filePath("heroic");
  const QString gameDir = temp.filePath("games/HollowKnight");
  const QString heroicPrefix = temp.filePath("prefixes/HollowKnight");
  QVERIFY(QDir().mkpath(heroicRoot + "/legendaryConfig/legendary"));
  QVERIFY(QDir().mkpath(heroicRoot + "/GamesConfig"));
  QVERIFY(QDir().mkpath(gameDir));
  QVERIFY(QDir().mkpath(heroicPrefix));
  writeFile(heroicRoot + "/legendaryConfig/legendary/installed.json",
            QStringLiteral(R"({"hk-app":{"app_name":"hk-app","title":"Hollow Knight","install_path":"%1"}})")
                .arg(gameDir)
                .toUtf8());
  writeFile(heroicRoot + "/GamesConfig/hk-app.json",
            QStringLiteral(R"({"hk-app":{"winePrefix":"%1"}})").arg(heroicPrefix).toUtf8());
  const HeroicScanResult heroicScan = HeroicScanner::scan({heroicRoot});
  QCOMPARE(heroicScan.games.size(), 1);
  QCOMPARE(heroicScan.games.first().winePrefix, QDir::cleanPath(heroicPrefix));

  // 2. Lutris YAML prefix extraction.
  const QString lutrisData = temp.filePath("lutris/data/lutris");
  const QString lutrisGamesDir = temp.filePath("lutris/config/lutris/games");
  const QString lutrisPrefix = temp.filePath("prefixes/LutrisGame");
  QVERIFY(QDir().mkpath(lutrisData));
  QVERIFY(QDir().mkpath(lutrisGamesDir));
  QVERIFY(QDir().mkpath(lutrisPrefix));
  const QString pgaDb = lutrisData + "/pga.db";
  {
    const QString conn = QStringLiteral("lutris-prefix-test");
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
      db.setDatabaseName(pgaDb);
      QVERIFY(db.open());
      QSqlQuery q(db);
      QVERIFY(q.exec(QStringLiteral(
          "CREATE TABLE games (id INTEGER PRIMARY KEY, slug TEXT, name TEXT, runner TEXT, "
          "directory TEXT, platform TEXT, year INTEGER, lastplayed INTEGER, playtime REAL, "
          "installed INTEGER, configpath TEXT)")));
      q.prepare(QStringLiteral(
          "INSERT INTO games VALUES (7, 'my-game', 'My Lutris Game', 'wine', ?, 'Windows', 2024, 0, 1.5, 1, 'my-game-123')"));
      q.addBindValue(temp.filePath("games/MyLutrisGame"));
      QVERIFY(q.exec());
      db.close();
    }
    QSqlDatabase::removeDatabase(conn);
  }
  writeFile(lutrisGamesDir + "/my-game-123.yml",
            QStringLiteral("game:\n  exe: drive_c/game.exe\n  prefix: '%1'\n")
                .arg(lutrisPrefix)
                .toUtf8());
  const LutrisScanResult lutrisScan = LutrisScanner::scan({pgaDb});
  QCOMPARE(lutrisScan.games.size(), 1);
  QCOMPARE(lutrisScan.games.first().winePrefix, QDir::cleanPath(lutrisPrefix));

  // 3. Faugus games.json prefix extraction.
  const QString faugusRoot = temp.filePath("faugus-launcher");
  const QString faugusPrefix = temp.filePath("prefixes/FaugusGame");
  QVERIFY(QDir().mkpath(faugusRoot));
  QVERIFY(QDir().mkpath(faugusPrefix));
  writeFile(faugusRoot + "/games.json",
            QStringLiteral(R"([{"gameid":"fg1","title":"Faugus Title","path":"/opt/fg/game.exe","prefix":"%1"}])")
                .arg(faugusPrefix)
                .toUtf8());
  const FaugusScanResult faugusScan = FaugusScanner::scan({faugusRoot});
  QCOMPARE(faugusScan.games.size(), 1);
  QCOMPARE(faugusScan.games.first().winePrefix, QDir::cleanPath(faugusPrefix));

  // Verify database migration & LauncherInstalls::read across all three models.
  const QString libDb = temp.filePath("library.sqlite3");
  {
    HeroicGameModel heroicModel(libDb);
    heroicModel.refreshFromRoots({heroicRoot});
    LutrisGameModel lutrisModel(libDb);
    lutrisModel.refreshFromDatabases({pgaDb});
    FaugusGameModel faugusModel(libDb);
    faugusModel.refreshFromRoots({faugusRoot});
  }
  const QString readConn = QStringLiteral("launcher-installs-read-test");
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), readConn);
    db.setDatabaseName(libDb);
    QVERIFY(db.open());
    const auto records = LauncherInstalls::read(db);
    QVERIFY(records.has_value());
    QCOMPARE(records->size(), 3);
    QCOMPARE(LauncherInstalls::title(db, QStringLiteral("Heroic"), gameDir),
             QStringLiteral("Hollow Knight"));
    db.close();
  }
  QSqlDatabase::removeDatabase(readConn);
}

void CoreTests::launcherInstallsMatchingAndPrecedence() {
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QStringLiteral("/")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath()));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/.wine")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/.local/bin")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/bin")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/Applications")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/AppImages")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/.local/opt")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QStringLiteral("/usr/sbin")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QStringLiteral("/usr/share")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QStringLiteral("/mnt/ssd")));
  QVERIFY(LauncherInstalls::isSafeMatchRoot(QDir::homePath() + QStringLiteral("/Applications/gow3")));
  QVERIFY(LauncherInstalls::isSafeMatchRoot(QDir::homePath() +
                                            QStringLiteral("/.local/bin/my-game-script.sh")));
  QVERIFY(LauncherInstalls::isSafeMatchRoot(QStringLiteral("/data/Games/Hades")));
  {
    QTemporaryDir customBin;
    QVERIFY(customBin.isValid());
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", (customBin.path() + QLatin1Char(':') + QString::fromLocal8Bit(oldPath)).toLocal8Bit());
    QVERIFY(!LauncherInstalls::isSafeMatchRoot(customBin.path()));
    qputenv("PATH", oldPath);
    QVERIFY(LauncherInstalls::isSafeMatchRoot(customBin.path()));
  }

  // A desktop entry whose Exec lives in ~/.local/bin without Path= defaults its directory to
  // ~/.local/bin. That shared bin directory must NEVER match unrelated binaries in ~/.local/bin,
  // while still matching the port's own wrapper and verified executable.
  {
    const QString localBin = QDir::homePath() + QStringLiteral("/.local/bin");
    const QVector<LauncherInstalls::Record> binPortRecords{
        {.source = QStringLiteral("Ports"),
         .sessionKey = QStringLiteral("bbport"),
         .title = QStringLiteral("Bloodborne"),
         .installPath = localBin,
         .executablePath = localBin + QStringLiteral("/bloodborne-trophies"),
         .extraExecutables = {QStringLiteral("/data/opt/bbport/0.7/Bloodborne-bbport.AppImage")},
         .launchArguments = {},
         .winePrefix = {}},
    };
    const QVector<ProcessSnapshot> unrelatedBinProc{
        {.pid = 401,
         .procStart = 4001,
         .comm = QStringLiteral("tone"),
         .arguments = {localBin + QStringLiteral("/tone")},
         .exePath = localBin + QStringLiteral("/tone")},
    };
    QVERIFY(LauncherInstalls::matchProcesses(unrelatedBinProc, binPortRecords).isEmpty());

    const QVector<ProcessSnapshot> realPortProc{
        {.pid = 402,
         .procStart = 4002,
         .comm = QStringLiteral("Bloodborne-bbpo"),
         .arguments = {QStringLiteral("/data/opt/bbport/0.7/Bloodborne-bbport.AppImage"),
                       QStringLiteral("--play")},
         .exePath = QStringLiteral("/data/opt/bbport/0.7/Bloodborne-bbport.AppImage")},
    };
    const auto matched = LauncherInstalls::matchProcesses(realPortProc, binPortRecords);
    QCOMPARE(matched.size(), 1);
    QCOMPARE(matched.first().pid, 402);
    QCOMPARE(matched.first().emulator, QStringLiteral("Ports"));
    QCOMPARE(matched.first().gamePath, QStringLiteral("bbport"));
  }

  // Epic/Heroic credential redaction never leaks -AUTH_PASSWORD or -epicuserid.
  const QStringList redacted = LauncherInstalls::redactArguments(
      {QStringLiteral("Game.exe"), QStringLiteral("-epicapp=Sugar"),
       QStringLiteral("-AUTH_PASSWORD=supersecret"), QStringLiteral("-epicuserid=12345"),
       QStringLiteral("--auth-password"), QStringLiteral("tok2")});
  QVERIFY(!redacted.join(QLatin1Char(' ')).contains(QStringLiteral("supersecret")));
  QVERIFY(!redacted.join(QLatin1Char(' ')).contains(QStringLiteral("12345")));
  QVERIFY(!redacted.join(QLatin1Char(' ')).contains(QStringLiteral("tok2")));
  QVERIFY(redacted.contains(QStringLiteral("-epicapp=Sugar")));

  const QVector<LauncherInstalls::Record> records{
      // Unique Heroic game with unique prefix + install path.
      {.source = QStringLiteral("Heroic"),
       .sessionKey = QStringLiteral("/data/Heroic/Hades"),
       .title = QStringLiteral("Hades"),
       .installPath = QStringLiteral("/data/Heroic/Hades"),
       .executablePath = {},
       .winePrefix = QStringLiteral("/data/Prefixes/Hades/pfx")},
      // Two Battle.net games sharing one prefix: bare prefix MUST NOT match; unique install dir DOES match.
      {.source = QStringLiteral("Battle.net"),
       .sessionKey = QStringLiteral("/data/Games/battlenet/drive_c/Games/Diablo IV"),
       .title = QStringLiteral("Diablo IV"),
       .installPath = QStringLiteral("/data/Games/battlenet/drive_c/Games/Diablo IV"),
       .executablePath = {},
       .winePrefix = QStringLiteral("/data/Games/battlenet")},
      {.source = QStringLiteral("Battle.net"),
       .sessionKey = QStringLiteral("/data/Games/battlenet/drive_c/Games/Overwatch"),
       .title = QStringLiteral("Overwatch 2"),
       .installPath = QStringLiteral("/data/Games/battlenet/drive_c/Games/Overwatch"),
       .executablePath = {},
       .winePrefix = QStringLiteral("/data/Games/battlenet")},
      // Manual native game keyed by id.
      {.source = QStringLiteral("Manual"),
       .sessionKey = QStringLiteral("manual-celeste"),
       .title = QStringLiteral("Celeste"),
       .installPath = QStringLiteral("/data/Native/Celeste"),
       .executablePath = QStringLiteral("/data/Native/Celeste/Celeste.bin.x86_64"),
       .winePrefix = {}},
  };

  const QVector<ProcessSnapshot> processes{
      // 1. Heroic game running under Wine with unique prefix.
      {.pid = 101,
       .procStart = 1001,
       .comm = QStringLiteral("Hades.exe"),
       .arguments = {QStringLiteral("Z:\\data\\Heroic\\Hades\\x64\\Hades.exe"),
                     QStringLiteral("-AUTH_PASSWORD=secret")},
       .exePath = QStringLiteral("/usr/bin/wine64-preloader"),
       .winePrefix = QStringLiteral("/data/Prefixes/Hades")},
      // 2. Battle.net game in shared prefix, identified by its specific install path.
      {.pid = 102,
       .procStart = 1002,
       .comm = QStringLiteral("Diablo IV.exe"),
       .arguments = {QStringLiteral("C:\\Games\\Diablo IV\\Diablo IV.exe")},
       .exePath = QStringLiteral("/usr/bin/wine64-preloader"),
       .winePrefix = QStringLiteral("/data/Games/battlenet")},
      // 3. Ambiguous process in shared Battle.net prefix (not in any game's install dir) -> MUST NOT match.
      {.pid = 103,
       .procStart = 1003,
       .comm = QStringLiteral("Agent.exe"),
       .arguments = {QStringLiteral("C:\\ProgramData\\Battle.net\\Agent\\Agent.exe")},
       .exePath = QStringLiteral("/usr/bin/wine64-preloader"),
       .winePrefix = QStringLiteral("/data/Games/battlenet")},
      // 4. Manual native game.
      {.pid = 104,
       .procStart = 1004,
       .comm = QStringLiteral("Celeste.bin.x86_64"),
       .arguments = {QStringLiteral("/data/Native/Celeste/Celeste.bin.x86_64")},
       .exePath = QStringLiteral("/data/Native/Celeste/Celeste.bin.x86_64")},
      // 5. Already claimed by a higher-priority matcher (e.g., RetroArch or Steam) -> MUST be skipped.
      {.pid = 105,
       .procStart = 1005,
       .comm = QStringLiteral("Celeste.bin.x86_64"),
       .arguments = {QStringLiteral("/data/Native/Celeste/Celeste.bin.x86_64")},
       .exePath = QStringLiteral("/data/Native/Celeste/Celeste.bin.x86_64")},
  };

  const auto matches = LauncherInstalls::matchProcesses(processes, records, {105});
  QCOMPARE(matches.size(), 3);
  QCOMPARE(matches[0].emulator, QStringLiteral("Heroic"));
  QCOMPARE(matches[0].gamePath, QStringLiteral("/data/Heroic/Hades"));
  QCOMPARE(matches[1].emulator, QStringLiteral("Battle.net"));
  QCOMPARE(matches[1].gamePath, QStringLiteral("/data/Games/battlenet/drive_c/Games/Diablo IV"));
  QCOMPARE(matches[2].emulator, QStringLiteral("Manual"));
  QCOMPARE(matches[2].gamePath, QStringLiteral("manual-celeste"));

  // Reject system binary roots (/usr/bin/bash) as install folders and reject editors opening
  // files inside a Manual game's working directory.
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QStringLiteral("/usr/bin/bash")));
  QVERIFY(!LauncherInstalls::isSafeMatchRoot(QStringLiteral("/bin/sh")));
  const QVector<LauncherInstalls::Record> strictRecords{
      {.source = QStringLiteral("Ports"),
       .sessionKey = QStringLiteral("bash-wrapped-port"),
       .title = QStringLiteral("Bash Port"),
       .installPath = QStringLiteral("/usr/bin/bash"),
       .executablePath = QStringLiteral("/bin/bash"),
       .extraExecutables = {},
       .launchArguments = {QStringLiteral("/data/Ports/MyPort/run.sh")},
       .winePrefix = {}},
      {.source = QStringLiteral("Manual"),
       .sessionKey = QStringLiteral("manual-celeste"),
       .title = QStringLiteral("Celeste"),
       .installPath = QStringLiteral("/data/Native/Celeste"),
       .executablePath = QStringLiteral("/data/Native/Celeste/Celeste.bin.x86_64"),
       .extraExecutables = {},
       .launchArguments = {},
       .winePrefix = {}},
  };
  const QVector<ProcessSnapshot> strictProcs{
      // Unrelated shell must NEVER match a bash-wrapped port.
      {.pid = 201,
       .procStart = 2001,
       .comm = QStringLiteral("bash"),
       .arguments = {QStringLiteral("/usr/bin/bash")},
       .exePath = QStringLiteral("/usr/bin/bash")},
      // Editor opening README inside Manual game's working folder must NEVER match.
      {.pid = 202,
       .procStart = 2002,
       .comm = QStringLiteral("nvim"),
       .arguments = {QStringLiteral("nvim"), QStringLiteral("/data/Native/Celeste/README.txt")},
       .exePath = QStringLiteral("/usr/bin/nvim")},
      // The exact bash + declared script argument DOES match the port.
      {.pid = 203,
       .procStart = 2003,
       .comm = QStringLiteral("bash"),
       .arguments = {QStringLiteral("/bin/bash"), QStringLiteral("/data/Ports/MyPort/run.sh")},
       .exePath = QStringLiteral("/usr/bin/bash")},
  };
  const auto strictMatches = LauncherInstalls::matchProcesses(strictProcs, strictRecords);
  QCOMPARE(strictMatches.size(), 1);
  QCOMPARE(strictMatches[0].pid, 203);
  QCOMPARE(strictMatches[0].emulator, QStringLiteral("Ports"));
  QCOMPARE(strictMatches[0].gamePath, QStringLiteral("bash-wrapped-port"));

  // Wrapped Port discovery (exec ./ge007) preserves the verified game binary so session
  // tracking matches the real running process after exec replaces the shell wrapper.
  {
    QTemporaryDir portDir;
    QVERIFY(portDir.isValid());
    const QString apps = portDir.filePath(QStringLiteral("applications"));
    const QString gameFolder = portDir.filePath(QStringLiteral("goldeneye"));
    QVERIFY(QDir().mkpath(apps));
    QVERIFY(QDir().mkpath(gameFolder));
    const QString wrapper = gameFolder + QStringLiteral("/play-goldeneye");
    const QString realBin = gameFolder + QStringLiteral("/ge007");
    writeFile(wrapper, "#!/bin/sh\nexec ./ge007 \"two words\"\n");
    writeFile(realBin, "binary");
    QVERIFY(QFile::setPermissions(wrapper, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    QVERIFY(QFile::setPermissions(realBin, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    writeFile(apps + QStringLiteral("/goldeneye.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=GoldenEye 007\n"
                             "Exec=\"%1\"\nPath=%2\nCategories=Game;\n")
                  .arg(wrapper, gameFolder)
                  .toUtf8());
    const LauncherScanResult portScan =
        NativePortScanner::scan({{apps}, {}}, PortCatalog::bundled());
    QCOMPARE(portScan.games.size(), 1);
    QVERIFY(portScan.games.first().matchExecutables.contains(QDir::cleanPath(realBin)));

    const QString portDb = portDir.filePath(QStringLiteral("library.sqlite3"));
    {
      LauncherGameModel portModel(
          {QStringLiteral("Ports"), QStringLiteral("native_port"), {}, {}}, portDb);
      portModel.applyScan(portScan);
    }
    const QString conn = QStringLiteral("wrapped-port-read-test");
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
      db.setDatabaseName(portDb);
      QVERIFY(db.open());
      const auto portRecords = LauncherInstalls::read(db);
      QVERIFY(portRecords.has_value());
      QCOMPARE(portRecords->size(), 1);
      const QVector<ProcessSnapshot> portProcs{
          {.pid = 301,
           .procStart = 3001,
           .comm = QStringLiteral("ge007"),
           .arguments = {QStringLiteral("./ge007"), QStringLiteral("two words")},
           .exePath = realBin},
      };
      const auto portMatches = LauncherInstalls::matchProcesses(portProcs, *portRecords);
      QCOMPARE(portMatches.size(), 1);
      QCOMPARE(portMatches[0].emulator, QStringLiteral("Ports"));
      QCOMPARE(portMatches[0].gamePath, QStringLiteral("goldeneye-pc-port"));
      db.close();
    }
    QSqlDatabase::removeDatabase(conn);
  }

  // Heroic, Lutris, and Faugus observe their imported playtime counters so newly recorded
  // sessions add on top of imported totals rather than staying hidden behind max(imported, recorded).
  {
    QTemporaryDir syncDir;
    QVERIFY(syncDir.isValid());
    const QString libDb = syncDir.filePath(QStringLiteral("library.sqlite3"));
    const QString sessDb = syncDir.filePath(QStringLiteral("sessions.sqlite3"));
    const QString heroicRoot = syncDir.filePath(QStringLiteral("heroic"));
    const QString gameDir = syncDir.filePath(QStringLiteral("games/Hades"));
    QVERIFY(QDir().mkpath(heroicRoot + QStringLiteral("/legendaryConfig/legendary")));
    QVERIFY(QDir().mkpath(heroicRoot + QStringLiteral("/store")));
    QVERIFY(QDir().mkpath(gameDir));
    writeFile(heroicRoot + QStringLiteral("/legendaryConfig/legendary/installed.json"),
              QStringLiteral(R"({"hades":{"app_name":"hades","title":"Hades","install_path":"%1"}})")
                  .arg(gameDir)
                  .toUtf8());
    writeFile(heroicRoot + QStringLiteral("/store/timestamp.json"),
              QByteArrayLiteral(R"({"hades":{"totalPlayed":600,"lastPlayed":"2025-01-01T00:00:00Z"}})"));

    PlaySessionStore store(sessDb);
    store.setEnabled(true);
    HeroicGameModel heroicModel(libDb);
    heroicModel.refreshFromRoots({heroicRoot});
    QCOMPARE(heroicModel.rowCount(), 1);
    QCOMPARE(heroicModel.index(0).data(GameRoles::PlaytimeSeconds).toLongLong(), 36000);
    // Attach PlaySessionStore after initial load: must observe the 10-hour imported baseline.
    heroicModel.setPlaySessions(&store);
    QCOMPARE(heroicModel.index(0).data(GameRoles::PlaytimeSeconds).toLongLong(), 36000);

    // Record 1 new hour outside the launcher; displayed total must become 11 hours (39600 s).
    {
      const QString conn = QStringLiteral("heroic-observe-session-test");
      {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(sessDb);
        QVERIFY(db.open());
        QVERIFY(SessionDatabase::ensureSchema(db));
        QVERIFY(SessionDatabase::insertClosedSession(db, gameDir, QStringLiteral("Heroic"), 1000,
                                                     4600, 3600, 42, 999));
        db.close();
      }
      QSqlDatabase::removeDatabase(conn);
    }
    store.setEnabled(false);
    store.setEnabled(true);
    QCOMPARE(heroicModel.index(0).data(GameRoles::PlaytimeSeconds).toLongLong(), 39600);
  }
}
