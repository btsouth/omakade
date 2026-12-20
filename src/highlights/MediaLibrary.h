#pragma once

#include <QList>
#include <QPair>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>

// Indexed game screenshots alongside highlight clips, with strict owned-media root checks.
// Screenshots stay in Omasnap's folder with Omasnap's naming; the library database only
// records which game each screenshot came from so Game Details can show clips and screenshots
// together without scanning unrelated pictures. Not part of Omakade backups.
namespace MediaLibrary {

struct Screenshot {
  qint64 id = 0;
  QString path;
  QString source;
  QString gameKey;
  QString title;
  qint64 createdAt = 0;
};

bool ensureSchema(QSqlDatabase& database);

// Resolves where Omasnap / Omarchy saves screenshots (matching omarchy-plugin/guide-files.py).
[[nodiscard]] QString defaultScreenshotsRoot(const QString& configRoot = {},
                                             const QString& homeDir = {});

// Canonical directories inside which Omakade is permitted to index or trash owned game media.
[[nodiscard]] QStringList approvedMediaRoots(const QString& clipRoot = {},
                                             const QString& screenshotRoot = {});

// True only when path is an existing regular, non-symlink file whose canonical path lies
// strictly inside one of approvedRoots and has an expected media extension.
[[nodiscard]] bool isOwnedMediaPath(const QString& path, const QStringList& approvedRoots);

// Records a newly captured screenshot if it is a verified owned image inside approvedRoots.
Screenshot recordScreenshot(QSqlDatabase& database, const QString& path, const QString& source,
                            const QString& gameKey, const QString& title, qint64 createdAt = 0,
                            const QStringList& approvedRoots = {});

[[nodiscard]] QVector<Screenshot> screenshotsForGames(
    QSqlDatabase& database, const QList<QPair<QString, QString>>& sourceKeys);

[[nodiscard]] Screenshot screenshotById(QSqlDatabase& database, qint64 id);
bool forgetScreenshot(QSqlDatabase& database, qint64 id);

// Moves a verified owned media file to the system trash. Refuses symlinks and any path
// outside approvedRoots.
bool trashOwnedMedia(const QString& path, const QStringList& approvedRoots,
                     QString* error = nullptr);

} // namespace MediaLibrary
