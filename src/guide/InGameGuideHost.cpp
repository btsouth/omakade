#include "guide/InGameGuide.h"

#include "gamemode/GameModeDesktop.h"
#include "gamemode/GameModeSession.h"
#include "launch/GameLauncher.h"
#include "library/GameRoles.h"
#include "library/UnifiedGameModel.h"

#include <QPointer>

namespace {
InGameGuide::HostCallbacks makeHostCallbacks(UnifiedGameModel* library, GameModeSession* gameMode,
                                             HyprlandGameModeCompositor* compositor,
                                             GameLauncher* launcher) {
  InGameGuide::HostCallbacks host;
  if (launcher != nullptr) {
    QPointer<GameLauncher> guarded(launcher);
    host.trackedGames = [guarded] {
      return guarded ? guarded->trackedGames() : QVariantList{};
    };
  }
  if (library != nullptr) {
    QPointer<UnifiedGameModel> guarded(library);
    host.lookupMetadata = [guarded](const QVariantMap& chosen) {
      QVariantMap metadata;
      if (!guarded || chosen.isEmpty()) return metadata;
      for (int row = 0; row < guarded->rowCount(); ++row) {
        for (const auto& value : guarded->installations(row)) {
          const auto installation = value.toMap();
          if (installation.value("source") != chosen.value("source") ||
              (installation.value("installPath") != chosen.value("path") &&
               installation.value("appId") != chosen.value("path") &&
               installation.value("appId") != chosen.value("appId") &&
               installation.value("launchTarget") != chosen.value("path")))
            continue;
          const auto index = guarded->index(row);
          for (const int role :
               {GameRoles::Title, GameRoles::CoverPath, GameRoles::HeroPath, GameRoles::LogoPath,
                GameRoles::PlaytimeSeconds, GameRoles::AchievementsTotal,
                GameRoles::AchievementsUnlocked, GameRoles::Tags})
            metadata.insert(QString::fromUtf8(GameRoles::names().value(role)), index.data(role));
          metadata.insert("appId", installation.value("appId"));
          return metadata;
        }
      }
      return metadata;
    };
  }
  if (gameMode != nullptr) {
    QPointer<GameModeSession> guarded(gameMode);
    host.sessionOutputName = [guarded] {
      return guarded ? guarded->sessionOutputName() : QString{};
    };
    host.gameModeParked = [guarded] { return guarded && guarded->parked(); };
  }
  if (compositor != nullptr) {
    host.focusWindow = [compositor](const QString& address) {
      return compositor->focusWindow(address);
    };
  }
  return host;
}
} // namespace

InGameGuide::InGameGuide(PlaySessionStore* sessions, UnifiedGameModel* library,
                         GameModeSession* gameMode, HyprlandGameModeCompositor* compositor,
                         GameLauncher* launcher, bool enabled, QObject* parent)
    : InGameGuide(sessions, makeHostCallbacks(library, gameMode, compositor, launcher), enabled,
                  parent) {}
