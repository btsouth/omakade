#pragma once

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

namespace CoreTestSupport {

void writeFile(const QString& path, const QByteArray& contents);

QByteArray binaryCString(const QByteArray& value);

QByteArray binaryKey(char type, const QByteArray& key);

QByteArray manifest(const QByteArray& appId, const QByteArray& name,
                    const QByteArray& installDirectory);

void createLutrisFixture(const QString& dataRoot);

void createRetroArchFixture(const QString& root);

QByteArray paramSfo(const QString& title, const QString& titleId, const QString& category,
                    const QString& savedataDirectory = {}, quint16 stringFormat = 0x0204);

void createCemuFixture(const QString& root, const QString& gamesDirectory);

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

inline auto redirectPath(const QString& path) {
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

inline auto redirectVariable(const char* name, const QByteArray& value) {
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

// Keep the fixture alive until the test has observed it. The directory also
// lets it exit after an assertion failure and temporary directory cleanup.
inline constexpr auto kWaitForGameRelease =
    "i=0; while [ ! -e release-game ] && [ -d \"$PWD\" ] && [ \"$i\" -lt 1500 ]; do sleep .02; i=$((i + 1)); done\n";

} // namespace CoreTestSupport
