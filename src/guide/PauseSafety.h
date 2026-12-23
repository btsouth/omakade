#pragma once

#include <QByteArray>
#include <QString>
#include <QVariantMap>

// Decides whether the guide may freeze a game on its own. Freezing drops an online game's
// connection, so a multiplayer game never pauses on its own, a single-player game pauses while
// it is not connected to anyone, and a game nothing is known about pauses only while it has no
// outside connection at all.
namespace PauseSafety {

enum class PlayMode { Unknown, SinglePlayer, Multiplayer };

// What Omakade already knows: tags, the source, and the game modes from IGDB.
[[nodiscard]] PlayMode classify(const QVariantMap& session, const QVariantMap& metadata);
// Any sign of multiplayer wins, whichever source it came from.
[[nodiscard]] PlayMode combine(PlayMode a, PlayMode b);
// Whether a game nobody set a preference for pauses, given the connection check that follows.
// An unknown Steam game does not: Steam itself can carry a match, outside the game's process.
[[nodiscard]] bool pausesByDefault(PlayMode mode, const QString& source);
// An emulator Omakade knows. Its own netplay shows up as a live connection.
[[nodiscard]] bool isEmulator(const QString& source);

// The stores' own lists of game modes. A game is single-player only when its store says so
// and lists nothing played with others, local play included: stores leave online co-op off
// games that gained it later.
[[nodiscard]] PlayMode fromSteam(const QByteArray& json, const QString& appId);
[[nodiscard]] PlayMode fromGog(const QByteArray& json);
[[nodiscard]] PlayMode fromXbox(const QByteArray& json, const QString& storeId);
[[nodiscard]] PlayMode fromEpic(const QByteArray& json);

// One /proc/net/tcp or udp table row that belongs to the game.
struct Socket {
  bool udp = false;
  int state = 0;
  QString local, remote; // procfs hex addresses, without the port.
  int localPort = 0, remotePort = 0;
};
// Idle: an unconnected UDP socket on a random port. Steam's networking library opens a few
// dozen in games that never go online, and also plays through them, so only traffic tells.
// Web: a web request, which is mostly news or telemetry but can be a whole online game.
enum class Connection { None, Web, Idle, Playing };
// Playing is a connection to other players or a game server. Name lookups, device discovery
// and anything inside this computer are None.
[[nodiscard]] Connection connection(const Socket& socket, int firstRandomPort, int lastRandomPort);
// UDP datagrams sent and received since boot, from /proc/net/snmp and snmp6.
[[nodiscard]] qint64 udpDatagrams(const QByteArray& snmp, const QByteArray& snmp6);
// Reads the live connections of a game, its children and the Wine server that holds a
// Windows game's sockets. Also true when they cannot be read. Idle sockets count when UDP
// data is moving on this computer: Linux does not say whose it is, so another app's can keep
// a game running, never the reverse. Blocks for up to half a second, so it belongs in the
// pause guard.
enum class Check {
  Usual,      // Web requests do not count.
  IgnoreIdle, // Nor do idle sockets: a single-player game with Steam's library in it.
  Any         // Every outside connection counts: nothing is known about the game.
};
[[nodiscard]] bool connectedNow(qint64 pid, Check check = Check::Usual);

} // namespace PauseSafety
