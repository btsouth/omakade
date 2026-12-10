#include "tracking/EpicGames.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>

namespace EpicGames {

QString dataRoot() {
  return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
                         QStringLiteral("/com.epicgames.eglv2"));
}

QString compatDataRoot(const QString& dataRoot) {
  return QDir::cleanPath(dataRoot + QStringLiteral("/compat/compatdata"));
}

QString winePrefix(const QString& dataRoot, const QString& appName) {
  if (dataRoot.isEmpty() || !validId(appName)) return {};
  return compatDataRoot(dataRoot) + QLatin1Char('/') + appName + QStringLiteral("/pfx");
}

bool validId(const QString& id) {
  static const QRegularExpression pattern(
      QRegularExpression::anchoredPattern(QStringLiteral("[A-Za-z0-9_.-]{1,128}")));
  return pattern.match(id).hasMatch() && id != QStringLiteral(".") && id != QStringLiteral("..");
}

QString appArgument(const QStringList& arguments) {
  static const QString key = QStringLiteral("-epicapp=");
  for (const QString& argument : arguments) {
    if (!argument.startsWith(key, Qt::CaseInsensitive)) continue;
    const QString value = argument.mid(key.size());
    return validId(value) ? value : QString{};
  }
  return {};
}

namespace {
// The library caches each Epic game as one JSON record per row.
template <typename Visit> bool readRows(const QSqlDatabase& database, Visit visit) {
  QSqlQuery query(database);
  if (!query.exec(QStringLiteral("SELECT game_id, record FROM epic_games WHERE observed_at > 0")))
    return false;
  while (query.next()) {
    const QJsonObject record = QJsonDocument::fromJson(query.value(1).toByteArray()).object();
    visit(query.value(0).toString(), record);
  }
  return !query.lastError().isValid();
}
} // namespace

std::optional<QHash<QString, QString>> read(const QSqlDatabase& database) {
  QHash<QString, QString> games;
  const bool okay = readRows(database, [&games](const QString& appName, const QJsonObject& record) {
    const QString path = record.value(QStringLiteral("path")).toString();
    if (validId(appName) && QDir::isAbsolutePath(path)) games.insert(appName, path);
  });
  if (!okay) return std::nullopt;
  return games;
}

QString title(const QSqlDatabase& database, const QString& gamePath) {
  QString found;
  if (gamePath.isEmpty()) return found;
  readRows(database, [&](const QString&, const QJsonObject& record) {
    if (found.isEmpty() && record.value(QStringLiteral("path")).toString() == gamePath)
      found = record.value(QStringLiteral("title")).toString();
  });
  return found;
}

bool sourceEnabled(const QString& configContents) {
  static const QRegularExpression pattern(
      QStringLiteral("(?m)^epic_enabled\\s*=\\s*(true|false)\\s*$"));
  const QRegularExpressionMatch match = pattern.match(configContents);
  return !match.hasMatch() || match.captured(1) == QStringLiteral("true");
}

} // namespace EpicGames
