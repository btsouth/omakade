#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// Runs `hyprctl` and builds the Lua that `hyprctl eval` takes. Game Mode and the game
// window tagger both drive Hyprland this way.
namespace HyprlandEval {

// Runs one command to completion. False when it is missing, stalls, or exits non-zero.
bool run(const QString& program, const QStringList& arguments, QByteArray* output = nullptr);

// Runs a Lua script through `hyprctl eval`. True only when Hyprland answers "ok"; otherwise
// the answer goes to error.
bool eval(const QString& script, QString* error = nullptr);

// True when a Hyprland instance is set and answers `hyprctl eval "return 1"` with "ok".
[[nodiscard]] bool available();

// A double-quoted Lua string literal for any text.
[[nodiscard]] QString luaString(const QString& value);

// True for a Hyprland window address such as "0x55d2c3a0".
[[nodiscard]] bool validAddress(const QString& address);

} // namespace HyprlandEval
