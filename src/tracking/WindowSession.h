#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QVariantMap>

// A game Omakade follows by its compositor window rather than by a process. Web app
// sources (Game Vibes, Xbox Cloud Gaming) open in a browser window that may share a
// process with the user's own browser, so nothing about such a game may ever be
// signalled: it is followed, focused and closed by its window alone. A published window
// session carries kind "window", the window's address and class, and never a pid.
namespace WindowSession {

inline constexpr char kKind[] = "window";

// Sources whose games are window sessions (per-source registry: Game Vibes, Xbox Cloud Gaming).
[[nodiscard]] bool isWindowSessionSource(const QString& source);
// True for a published session of kind "window".
[[nodiscard]] bool isWindowSession(const QVariantMap& session);
[[nodiscard]] bool isWindowSession(const QJsonObject& session);
// True when a `hyprctl -j clients` entry is this source's window: its class or initial
// class matches, and it is mapped.
[[nodiscard]] bool matches(const QJsonObject& client, const QString& source);
// True when the window class names this source's window.
[[nodiscard]] bool matchesClass(const QString& windowClass, const QString& source);
// This source's window among the clients: the one at `preferredAddress` when it is still
// this source's window, else the first matching one not in `excludedAddresses`. Empty
// when there is none.
[[nodiscard]] QJsonObject find(const QJsonArray& clients, const QString& source,
                               const QString& preferredAddress = {},
                               const QSet<QString>& excludedAddresses = {});
// The Lua that asks Hyprland to close the window at this address.
[[nodiscard]] QString closeScript(const QString& address);
[[nodiscard]] bool validAddress(const QString& address);

enum class CloseResult { Closed, StillOpen, NotFound, Failed };
// Reads the clients, and when the window at `address` is still this source's window asks
// Hyprland to close it, then waits up to `waitMs` for it to go. Never signals a process.
[[nodiscard]] CloseResult close(const QString& address, const QString& source, int waitMs,
                                const QProcessEnvironment& environment =
                                    QProcessEnvironment::systemEnvironment());
// Reads `hyprctl -j clients`. False when hyprctl did not answer with a list.
bool readClients(const QProcessEnvironment& environment, QJsonArray* clients);

} // namespace WindowSession
