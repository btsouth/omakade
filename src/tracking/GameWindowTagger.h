#pragma once

#include "tracking/ProcFs.h"

#include <QByteArray>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include <functional>

// Tags the windows of games Omakade started with Hyprland's `game` tag, so Omarchy's own
// game rules apply to them: no idle while fullscreen, the touchpad stays on while typing,
// and newer Omarchy releases hide the pointer during controller play. Omarchy tags Steam's
// games, RetroArch and Game Vibes itself; this covers the rest Omakade launches directly.
//
// Launcher sources (Steam, Heroic, Lutris, Faugus, Xodus, Epic Games) are left alone: their
// games run under the launcher, and windows of a launcher's own process are never tagged.
class GameWindowTagger final : public QObject {
  Q_OBJECT

public:
  struct Tracked {
    qint64 pid = 0;
    qint64 procStart = -1;
  };
  struct Target {
    QString address;
    // The compositor's focused window when the clients were read.
    bool active = false;
  };
  using TrackedGames = std::function<QVariantList()>;

  // games returns GameLauncher::trackedGames(): maps with source, pid and procStart.
  explicit GameWindowTagger(TrackedGames games, QObject* parent = nullptr);

  // False for sources whose games are started by another launcher.
  [[nodiscard]] static bool taggedSource(const QString& source);
  // The pid-tracked games from a trackedGames() list whose windows are tagged.
  [[nodiscard]] static QVector<Tracked> trackedForTagging(const QVariantList& games);
  // The mapped windows in a `hyprctl -j clients` answer that a tracked game owns, by its pid
  // or an ancestor's, and that carry no game tag yet. Skips ownPid's windows, a launcher's
  // own windows, a pid reused since it was tracked, and every address in skip.
  [[nodiscard]] static QVector<Target> windowsToTag(const QByteArray& clientsJson,
                                                    const QVector<Tracked>& tracked,
                                                    const QVector<ProcessSnapshot>& processes,
                                                    qint64 ownPid, const QSet<QString>& skip);
  [[nodiscard]] static QString tagScript(const QString& address);
  [[nodiscard]] static QString focusScript(const QString& address);

  // Call when a tracked game starts or ends. Starts listening for new windows while a tagged game
  // runs and stops when none does.
  void gamesChanged();
  // Reads the windows once and tags the new game windows.
  void scan();

private:
  void stop();
  void connectEvents();
  void tag(const Target& target);
  void forget(const QString& address);

  TrackedGames m_games;
  bool m_active = false;
  bool m_loggedUnavailable = false;
  QLocalSocket m_events;
  QByteArray m_eventBuffer;
  QTimer m_debounce;
  QTimer m_retry;
  int m_readFailures = 0;
  QSet<QString> m_givenUp;
  QHash<QString, int> m_failures;
};
