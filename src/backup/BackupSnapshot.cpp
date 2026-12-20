#include "backup/BackupSnapshot.h"
#include "launch/GamingTools.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace {
QString keyFor(const QJsonObject& row) {
  return row.value("source").toString() + QChar::Null + row.value("runner").toString() +
         QChar::Null + row.value("app_id").toString();
}
bool captureDatabase(QSqlDatabase& database, const QJsonObject& settings, BackupPayload* output,
                     QString* error, bool redactSensitiveEnv) {
  const auto fail = [&](const QString& message) {
    database.rollback();
    if (error)
      *error = message;
    return false;
  };
  if (!database.transaction())
    return fail("Could not start a consistent library snapshot.");
  BackupPayload payload;
  payload.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
  payload.settings = settings;
  QSqlQuery query(database);
  if (!query.exec("SELECT name FROM sqlite_master WHERE type='table'"))
    return fail("Could not inspect the library schema.");
  QSet<QString> tables;
  while (query.next())
    tables.insert(query.value(0).toString());
  QMap<QString, QJsonObject> flags;
  qint64 metadataBytes = 0;
  const auto storeFlag = [&](const QString& key, const QJsonObject& row) {
    if (flags.contains(key))
      metadataBytes -= QJsonDocument(flags.value(key)).toJson(QJsonDocument::Compact).size() + 1;
    metadataBytes += QJsonDocument(row).toJson(QJsonDocument::Compact).size() + 1;
    if (metadataBytes > BackupArchive::MaxManifestBytes)
      return false;
    flags.insert(key, row);
    return true;
  };
  struct LegacySource {
    QString table;
    QString source;
    QString appId;
    QString runner;
    QString where;
  };
  const QList<LegacySource> sources{
      {"games", "'Steam'", "app_id", "''"},
      {"lutris_games", "'Lutris'", "id", "''"},
      {"heroic_games", "CASE WHEN runner='gog-direct' THEN 'GOG' ELSE 'Heroic' END", "app_id",
       "COALESCE(runner, '')"},
      {"faugus_games", "'Faugus'", "game_id", "''"},
      {"xodus_games", "'Xodus Nexus'", "game_id", "''"},
      {"epic_games", "'Epic Games'", "game_id", "''"},
      {"retroarch_games", "'RetroArch'", "game_id", "''"},
      {"pcsx2_games", "'PCSX2'", "'path:' || path", "COALESCE(serial, '')"},
      {"ryujinx_games", "'Ryujinx'", "game_id", "COALESCE(flatpak_app_id, '')"},
      {"battlenet_games", "'Battle.net'", "game_id", "COALESCE(runner, '')"},
      {"dolphin_games", "'Dolphin'", "game_id", "COALESCE(flatpak_app_id, '')"},
      {"cemu_games", "'Cemu'", "game_id", "''"},
      {"xenia_games", "'Xenia'", "game_id", "''"},
      {"lichii_games", "'Lichii'", "game_id", "''"},
      {"shadps4_games", "'shadPS4'", "game_id", "COALESCE(flatpak_app_id, '')"},
      {"kyty_games", "'Kyty'", "game_id", "''"},
      {"native_port_games", "'Ports'", "game_id", "''"},
      {"game_vibes_games", "'Game Vibes'", "game_id", "''"},
      {"minecraft_games", "'Minecraft'", "game_id", "''"},
      {"geforcenow_games", "'GeForce NOW'", "game_id", "''"},
      {"xboxcloud_games", "'Xbox Cloud Gaming'", "game_id", "''"},
      {"bottles_games", "'Bottles'", "game_id", "''"},
      {"itch_games", "'Itch.io'", "game_id", "''"},
      {"scummvm_games", "'ScummVM'", "game_id", "''"},
      {"manual_games", "'Manual'", "id", "''", "WHERE active = 1"}};
  for (const auto& source : sources) {
    if (!tables.contains(source.table))
      continue;
    if (!query.exec(QStringLiteral("SELECT %1, %2, %3, favorite, hidden FROM %4 %5")
                        .arg(source.source, source.runner, source.appId, source.table,
                             source.where)))
      return fail("Could not read personal state for " + source.table + ".");
    while (query.next()) {
      QJsonObject row{{"source", query.value(0).toString()},
                      {"runner", query.value(1).toString()},
                      {"app_id", query.value(2).toString()},
                      {"favorite", query.value(3).toBool()},
                      {"hidden", query.value(4).toBool()}};
      if (!storeFlag(keyFor(row), row))
        return fail("Personal records exceed the backup metadata limit.");
      if (flags.size() > 100000)
        return fail("The library contains too many personal records for one backup.");
    }
  }
  qint64 recordCount = 0;
  qint64 artworkBytes = 0;
  QHash<QString, QString> assetForPath;
  const auto schemas = BackupArchive::tableColumns();
  for (auto schema = schemas.begin(); schema != schemas.end(); ++schema) {
    QJsonArray records;
    if (tables.contains(schema.key())) {
      if (!query.exec("PRAGMA table_info(" + schema.key() + ")"))
        return fail("Could not inspect a personal-data table.");
      QSet<QString> columns;
      while (query.next())
        columns.insert(query.value(1).toString());
      QStringList expressions;
      for (const auto& column : schema.value()) {
        if (schema.key() == "play_sessions" && column == "ended_at")
          expressions.append(
              "MAX(1, started_at, CASE WHEN ended_at=0 THEN heartbeat_at ELSE ended_at END)");
        else if (columns.contains(column))
          expressions.append(column);
        else if (schema.key() == "game_organization" && column == "pinned")
          expressions.append("0");
        else if (schema.key() == "play_baselines" &&
                 (column == "imported_seconds" || column == "observed_seconds"))
          // A database from before the recorded-time watermark existed. The column
          // default marks the row unobserved and the migration on the next open fills
          // it in, the same way it does for a live database from that release.
          expressions.append("-1");
        else if (schema.key() == "artwork_overrides" &&
                 (column == "hero_path" || column == "logo_path"))
          expressions.append("''");
        else if (schema.key() == "launch_tools" &&
                 (column == "gamescope_width" || column == "gamescope_height" ||
                  column == "gamescope_fps_limit" || column == "gamescope_vrr" ||
                  column == "gamescope_hdr"))
          expressions.append("0");
        else if (schema.key() == "launch_tools" && column == "gamescope_sharpness")
          expressions.append("-1");
        else if (schema.key() == "launch_tools" &&
                 (column == "gamescope_scaler" || column == "gamescope_filter" ||
                  column == "custom_args_json" || column == "custom_env_json" ||
                  column == "proton_runner"))
          expressions.append("''");
        else
          return fail("The personal-data schema is unsupported: " + schema.key() + ".");
      }
      // Removed manual games stay in the table as inactive rows; they are not
      // personal data worth carrying to another machine.
      const QString where = schema.key() == "manual_games" ? " WHERE active = 1" : QString();
      if (!query.exec("SELECT " + expressions.join(", ") + " FROM " + schema.key() + where))
        return fail("Could not read the personal-data table " + schema.key() + ".");
      while (query.next()) {
        if (++recordCount > 100000)
          return fail("The library contains too many personal records for one backup.");
        QJsonObject row;
        bool danglingArtwork = false;
        for (int index = 0; index < schema.value().size(); ++index) {
          const QString column = schema.value().at(index);
          const auto value = query.value(index);
          if (column == "favorite" || column == "hidden" || column == "active" ||
              column == "is_primary" || column == "pinned" || column == "gamescope_vrr" ||
              column == "gamescope_hdr") {
            row.insert(column, schema.key() == "user_game_flags" && value.isNull()
                                   ? QJsonValue(QJsonValue::Null)
                                   : QJsonValue(value.toBool()));
          } else if (column == "created_at" || column == "updated_at" ||
                     column == "last_launched" || column == "launch_count" ||
                     column == "linked_at" || column == "position" || column == "started_at" ||
                     column == "ended_at" || column == "seconds" ||
                     column == "baseline_seconds" || column == "captured_at" ||
                     column == "schema" || column == "imported_seconds" ||
                     column == "observed_seconds" || column == "gamescope_width" ||
                     column == "gamescope_height" || column == "gamescope_sharpness" ||
                     column == "gamescope_fps_limit")
            row.insert(column, double(value.toLongLong()));
          else if (schema.key() == "launch_tools" && column == "custom_env_json") {
            // Strip sensitive keys (tokens, secrets, passwords, cookies, auth) for portable
            // backup exports, while keeping complete values in private local undo copies.
            if (redactSensitiveEnv) {
              const auto env = GamingTools::parseCustomEnvJson(value.toString());
              row.insert(column, GamingTools::serializeCustomEnvJson(env, true));
            } else {
              row.insert(column, value.toString());
            }
          } else if (schema.key() == "artwork_overrides" && column.endsWith("_path")) {
            const QString path = value.toString();
            if (path.isEmpty()) {
              row.insert(column, "");
              continue;
            }
            if (!assetForPath.contains(path)) {
              QFile image(path);
              if (!image.open(QIODevice::ReadOnly)) {
                // The override points at a file that is gone. The library already
                // falls back to provider artwork for it, so drop it from the backup
                // instead of blocking every export on a file nobody can repair.
                danglingArtwork = true;
                row.insert(column, "");
                continue;
              }
              if (image.size() > BackupArchive::MaxImageBytes)
                return fail("Custom artwork is too large. Reset it before backing up.");
              const auto bytes = image.read(BackupArchive::MaxImageBytes + 1);
              const auto name = BackupArchive::artworkName(bytes, error);
              if (name.isEmpty())
                return fail("Custom artwork is invalid. Repair or reset it before backing up.");
              if (!payload.artwork.contains(name)) {
                artworkBytes += bytes.size();
                if (artworkBytes > BackupArchive::MaxTotalBytes)
                  return fail("Custom artwork exceeds the backup size limit.");
                if (payload.artwork.size() >= BackupArchive::MaxArtworkFiles)
                  return fail("The backup contains too many artwork files.");
                payload.artwork.insert(name, bytes);
              }
              assetForPath.insert(path, name);
            }
            row.insert(column, assetForPath.value(path));
          } else {
            const QString text = value.toString();
            if (text.size() > 128 * 1024)
              return fail("A personal record exceeds the backup size limit.");
            row.insert(column, text);
          }
        }
        if (schema.key() == "game_metadata") {
          const auto doc = QJsonDocument::fromJson(row.value("payload").toString().toUtf8());
          if (!doc.isObject())
            return fail("Stored game metadata is invalid.");
          const auto saved = doc.object();
          QJsonObject choice;
          if (saved.value("rejected").toBool()) {
            choice.insert("rejected", true);
          } else if (saved.value("manualMatch").toBool() && saved.value("igdbId").toInteger() > 0) {
            choice.insert("manualMatch", true);
            choice.insert("igdbId", saved.value("igdbId"));
          } else {
            continue; // Provider descriptions and downloaded paths are regenerable cache.
          }
          row.insert("payload",
                     QString::fromUtf8(QJsonDocument(choice).toJson(QJsonDocument::Compact)));
        }
        if (danglingArtwork) {
          bool anyArtwork = false;
          for (const QString& column : schema.value())
            if (column.endsWith("_path") && !row.value(column).toString().isEmpty())
              anyArtwork = true;
          if (!anyArtwork)
            continue;
        }
        if (schema.key() == "user_game_flags") {
          const QString key = keyFor(row);
          auto merged = flags.value(key, row);
          for (const QString& flag : {QStringLiteral("favorite"), QStringLiteral("hidden")})
            if (!row.value(flag).isNull())
              merged.insert(flag, row.value(flag));
          if (!storeFlag(key, merged))
            return fail("Personal records exceed the backup metadata limit.");
        } else {
          metadataBytes += QJsonDocument(row).toJson(QJsonDocument::Compact).size() + 1;
          if (metadataBytes > BackupArchive::MaxManifestBytes)
            return fail("Personal records exceed the backup metadata limit.");
          records.append(row);
        }
      }
    }
    // Per-game gaming tools are left out when there are none, so a library without them
    // still restores in a release from before they existed.
    if (schema.key() == "launch_tools" && records.isEmpty())
      continue;
    if (schema.key() != "user_game_flags")
      payload.library.insert(schema.key(), records);
  }
  QJsonArray personalFlags;
  for (const auto& flag : flags)
    personalFlags.append(flag);
  payload.library.insert("user_game_flags", personalFlags);
  if (!BackupArchive::validate(payload, error)) {
    database.rollback();
    return false;
  }
  if (!database.commit())
    return fail("Could not complete the library snapshot.");
  *output = std::move(payload);
  return true;
}
} // namespace

bool BackupSnapshot::capture(const QString& path, const QJsonObject& settings,
                             BackupPayload* output, QString* error, bool redactSensitiveEnv) {
  if (error)
    error->clear();
  if (!output || !QFileInfo(path).isFile()) {
    if (error)
      *error = "The library database does not exist.";
    return false;
  }
  const QString connection = "omakade-backup-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  bool okay = false;
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
    database.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
    database.setDatabaseName(path);
    if (database.open())
      okay = captureDatabase(database, settings, output, error, redactSensitiveEnv);
    else if (error)
      *error = "Could not open the library database for backup.";
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
  return okay;
}

bool BackupSnapshot::damaged(const QString& path) {
  if (!QFileInfo(path).isFile() || QFileInfo(path).isSymLink())
    return false;
  const QString connection = "omakade-check-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  bool result = false;
  {
    auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
    database.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
    database.setDatabaseName(path);
    if (!database.open()) {
      result = true;
    } else {
      QSqlQuery query(database);
      if (!query.exec("PRAGMA quick_check")) {
        const int code = query.lastError().nativeErrorCode().toInt() & 0xff;
        // SQLITE_READONLY here means a hot rollback journal that only a writer can
        // roll back, which Omakade does when it opens the library.
        result = code != 5 && code != 6 && code != 8; // BUSY, LOCKED, READONLY
      } else {
        result = !query.next() || query.value(0).toString() != "ok";
      }
    }
    database.close();
  }
  QSqlDatabase::removeDatabase(connection);
  return result;
}
