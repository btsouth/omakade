#pragma once

#include <QHash>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

#include <optional>

// What the recorder and the stop path know about Epic's own Linux launcher. Its games run
// under the launcher's Proton in a prefix of their own, `<data>/compat/compatdata/<AppName>/pfx`,
// with `-epicapp=<AppName>` among their arguments. The same arguments carry the account's
// login code, so nothing here keeps, logs or returns an argument other than that one value.
namespace EpicGames {

// The source name the library and the recorder use.
inline const QString kSource = QStringLiteral("Epic Games");

// `$XDG_DATA_HOME/com.epicgames.eglv2`, the launcher's data folder.
[[nodiscard]] QString dataRoot();
// The folder each game's prefix lives in, under a data folder.
[[nodiscard]] QString compatDataRoot(const QString& dataRoot);
// The Wine prefix the launcher gives a game, or an empty string for an invalid name.
[[nodiscard]] QString winePrefix(const QString& dataRoot, const QString& appName);

// True for an Epic namespace, item id or app name: letters, digits, dot, underscore and
// dash only, so it can be placed in a path or a link as it is.
[[nodiscard]] bool validId(const QString& id);

// The value of `-epicapp=` in a game's arguments, or an empty string. Only that value is
// read; the rest of the arguments are never copied.
[[nodiscard]] QString appArgument(const QStringList& arguments);

// The installed games the library last saw, by app name: the install folder their play is
// recorded against. Read from the library's `epic_games` table; nullopt when the read
// fails, so a busy database keeps the last good table.
[[nodiscard]] std::optional<QHash<QString, QString>> read(const QSqlDatabase& database);
// The title the library shows for an install folder, or an empty string.
[[nodiscard]] QString title(const QSqlDatabase& database, const QString& gamePath);

// The namespace Epic's store knows a game by, which is also its achievement sandbox, from the
// library's cache of the launcher's games. Empty when it is not there.
[[nodiscard]] QString nameSpace(const QSqlDatabase& database, const QString& appName);
// The same for a game Heroic installed, from Legendary's own file for it. Heroic's config
// folder is looked up in the usual places, its Flatpak's included.
[[nodiscard]] QString heroicNameSpace(const QString& appName);

// The `epic_enabled` setting in config.toml. An absent key means on.
[[nodiscard]] bool sourceEnabled(const QString& configContents);

} // namespace EpicGames
