#include "highlights/HighlightClips.h"

#include "highlights/ClipLibrary.h"
#include "highlights/HighlightSettings.h"
#include "highlights/MediaLibrary.h"
#include "tracking/SessionDatabase.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMetaObject>
#include <QUrl>
#include <QUuid>
#include <algorithm>

HighlightClips::HighlightClips(const QString& databasePath, QObject* parent)
    : QObject(parent), m_databasePath(databasePath) {}

HighlightClips::~HighlightClips() { closeDatabase(); }

void HighlightClips::closeDatabase() {
  if (m_database.isValid()) m_database.close();
  m_database = QSqlDatabase();
  if (!m_connection.isEmpty()) QSqlDatabase::removeDatabase(m_connection);
  m_connection.clear();
}

bool HighlightClips::open() {
  if (m_databasePath.isEmpty()) return false;
  if (m_database.isValid() && m_database.isOpen()) return true;
  // A failed attempt, such as on a busy database, leaves its connection registered.
  closeDatabase();
  m_connection = QStringLiteral("omakade-clips-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
  if (SessionDatabase::open(m_database, m_databasePath, m_connection)) return true;
  closeDatabase();
  return false;
}

QVariantList HighlightClips::clipsFor(const QVariantList& installations) {
  QVariantList result;
  if (!open()) return result;
  QList<QPair<QString, QString>> keys;
  for (const QVariant& value : installations) {
    const QVariantMap installation = value.toMap();
    const QString source = installation.value(QStringLiteral("source")).toString();
    // Sessions name a Steam game (and a native port) by its id and anything else by its path.
    for (const QString& field : {QStringLiteral("appId"), QStringLiteral("installPath"), QStringLiteral("launchTarget")}) {
      const QString key = installation.value(field).toString();
      if (!key.isEmpty() && !keys.contains(qMakePair(source, key))) keys.append({source, key});
    }
  }
  const QLocale locale;
  for (const ClipLibrary::Clip& clip : ClipLibrary::forGames(m_database, keys)) {
    const QString image = ClipLibrary::thumbnailPath(clip.path, m_thumbnailRoot);
    const bool ready = QFileInfo(image).size() > 0;
    if (!ready && !m_thumbnailsPending.contains(clip.path) &&
        !m_thumbnailsFailed.contains(clip.path)) {
      m_thumbnailsPending.insert(clip.path);
      m_thumbnailQueue.enqueue({clip.path, m_thumbnailRoot});
    }
    const QDateTime when = QDateTime::fromSecsSinceEpoch(clip.createdAt);
    result.append(QVariantMap{
        {QStringLiteral("kind"), QStringLiteral("clip")},
        {QStringLiteral("id"), clip.id},
        {QStringLiteral("path"), clip.path},
        {QStringLiteral("url"), QUrl::fromLocalFile(clip.path).toString()},
        {QStringLiteral("image"), ready ? QUrl::fromLocalFile(image).toString() : QString()},
        {QStringLiteral("seconds"), clip.seconds},
        {QStringLiteral("trigger"), clip.trigger},
        {QStringLiteral("label"), clip.label},
        {QStringLiteral("createdAt"), clip.createdAt},
        {QStringLiteral("when"), locale.toString(when.date(), QLocale::ShortFormat) + QStringLiteral(" · ") +
                                     locale.toString(when.time(), QLocale::ShortFormat)},
    });
  }
  startPendingThumbnails();
  return result;
}

QVariantList HighlightClips::screenshotsFor(const QVariantList& installations) {
  QVariantList result;
  if (!open()) return result;
  QList<QPair<QString, QString>> keys;
  for (const QVariant& value : installations) {
    const QVariantMap installation = value.toMap();
    const QString source = installation.value(QStringLiteral("source")).toString();
    for (const QString& field : {QStringLiteral("appId"), QStringLiteral("installPath"), QStringLiteral("launchTarget")}) {
      const QString key = installation.value(field).toString();
      if (!key.isEmpty() && !keys.contains(qMakePair(source, key))) keys.append({source, key});
    }
  }
  const QLocale locale;
  for (const MediaLibrary::Screenshot& shot : MediaLibrary::screenshotsForGames(m_database, keys)) {
    const QDateTime when = QDateTime::fromSecsSinceEpoch(shot.createdAt);
    const QString fileUrl = QUrl::fromLocalFile(shot.path).toString();
    result.append(QVariantMap{
        {QStringLiteral("kind"), QStringLiteral("screenshot")},
        {QStringLiteral("id"), shot.id},
        {QStringLiteral("path"), shot.path},
        {QStringLiteral("url"), fileUrl},
        {QStringLiteral("image"), fileUrl},
        {QStringLiteral("seconds"), 0},
        {QStringLiteral("trigger"), QStringLiteral("screenshot")},
        {QStringLiteral("label"), QStringLiteral("Screenshot")},
        {QStringLiteral("createdAt"), shot.createdAt},
        {QStringLiteral("when"), locale.toString(when.date(), QLocale::ShortFormat) + QStringLiteral(" · ") +
                                     locale.toString(when.time(), QLocale::ShortFormat)},
    });
  }
  return result;
}

QVariantList HighlightClips::mediaFor(const QVariantList& installations) {
  QVariantList combined = clipsFor(installations);
  const QVariantList shots = screenshotsFor(installations);
  combined.append(shots);
  std::sort(combined.begin(), combined.end(), [](const QVariant& a, const QVariant& b) {
    const QVariantMap ma = a.toMap();
    const QVariantMap mb = b.toMap();
    const qint64 ta = ma.value(QStringLiteral("createdAt")).toLongLong();
    const qint64 tb = mb.value(QStringLiteral("createdAt")).toLongLong();
    if (ta != tb) return ta > tb;
    return ma.value(QStringLiteral("id")).toLongLong() > mb.value(QStringLiteral("id")).toLongLong();
  });
  return combined;
}

void HighlightClips::startPendingThumbnails() {
  constexpr int maxRunningThumbnails = 2;
  while (m_runningThumbnails < maxRunningThumbnails && !m_thumbnailQueue.isEmpty()) {
    const auto request = m_thumbnailQueue.dequeue();
    ++m_runningThumbnails;
    ClipLibrary::makeThumbnail(request.path, this, [this, path = request.path](const QString& made) {
      // Completion may be synchronous when FFmpeg is missing. Post it so draining
      // a queue of those failures never recurses on the calling stack.
      QMetaObject::invokeMethod(this, [this, path, made] {
        --m_runningThumbnails;
        m_thumbnailsPending.remove(path);
        if (made.isEmpty())
          m_thumbnailsFailed.insert(path);
        startPendingThumbnails();
        if (!made.isEmpty()) {
          ++m_revision;
          emit changed();
        }
      }, Qt::QueuedConnection);
    }, request.root);
  }
}

void HighlightClips::play(const QString& path) {
  if (QFileInfo(path).isFile()) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void HighlightClips::showInFolder(const QString& path) {
  const QFileInfo info(path);
  if (info.dir().exists()) QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}

void HighlightClips::openFolder() {
  const QString folder = HighlightSettings::folder();
  QDir().mkpath(folder);
  QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void HighlightClips::openScreenshotsFolder() {
  const QString folder = MediaLibrary::defaultScreenshotsRoot();
  QDir().mkpath(folder);
  QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

bool HighlightClips::moveToTrash(qint64 id) {
  if (!open()) return false;
  const ClipLibrary::Clip clip = ClipLibrary::byId(m_database, id);
  if (clip.id == 0) return false;
  // Named from the file's path and time, so it has to be found before the file moves.
  const QString image = ClipLibrary::thumbnailPath(clip.path, m_thumbnailRoot);
  const QStringList roots =
      m_approvedRoots.isEmpty() ? MediaLibrary::approvedMediaRoots() : m_approvedRoots;
  // A file already gone is forgotten as well; any existing file must be verified owned media.
  if (QFileInfo::exists(clip.path) && !MediaLibrary::trashOwnedMedia(clip.path, roots)) {
    return false;
  }
  QFile::remove(image);
  const bool forgotten = ClipLibrary::forget(m_database, id);
  ++m_revision;
  emit changed();
  return forgotten;
}

bool HighlightClips::moveScreenshotToTrash(qint64 id) {
  if (!open()) return false;
  const MediaLibrary::Screenshot shot = MediaLibrary::screenshotById(m_database, id);
  if (shot.id == 0) return false;
  const QStringList roots =
      m_approvedRoots.isEmpty() ? MediaLibrary::approvedMediaRoots() : m_approvedRoots;
  if (QFileInfo::exists(shot.path) && !MediaLibrary::trashOwnedMedia(shot.path, roots)) {
    return false;
  }
  const bool forgotten = MediaLibrary::forgetScreenshot(m_database, id);
  ++m_revision;
  emit changed();
  return forgotten;
}

void HighlightClips::refresh() {
  // ffmpeg may have been installed since a still failed.
  m_thumbnailsFailed.clear();
  ++m_revision;
  emit changed();
}
