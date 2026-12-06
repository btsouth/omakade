#include "library/DolphinGameModel.h"

#include "library/GameRoles.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>

#include <memory>

namespace {
// GameTDB covers are a few hundred pixels on a side; anything far outside that is not one.
constexpr int kMinimumCoverSide = 16;
constexpr int kMaximumCoverSide = 4096;

// A full decode, not a magic check: only a PNG that reads back at a cover's size is cached.
bool decodesAsCover(const QByteArray& bytes) {
  QBuffer buffer;
  buffer.setData(bytes);
  if (!buffer.open(QIODevice::ReadOnly)) {
    return false;
  }
  QImageReader reader(&buffer, "png");
  const QSize size = reader.size();
  if (!reader.canRead() || size.width() < kMinimumCoverSide || size.height() < kMinimumCoverSide ||
      size.width() > kMaximumCoverSide || size.height() > kMaximumCoverSide) {
    return false;
  }
  const QImage image = reader.read();
  return !image.isNull() && image.size() == size;
}
} // namespace

DolphinGameModel::DolphinGameModel(const QString& omakadeDatabasePath,
                                   PlaySessionStore* playSessions, QObject* parent)
    : CachedGameModel(QStringLiteral("dolphin"), playSessions, parent) {
  connectPlaySessions({GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText,
                       GameRoles::PlaytimeProvenance, GameRoles::LastPlayed});
  m_coverWriteTimer.setSingleShot(true);
  m_coverWriteTimer.setInterval(750);
  connect(&m_coverWriteTimer, &QTimer::timeout, this, &DolphinGameModel::flushCoverWrites);
  connect(&m_scanWatcher, &QFutureWatcher<DolphinScanResult>::finished, this, [this] {
    m_scanning = false;
    applyScan(m_scanWatcher.result());
    emit statusChanged();
  });
  if (openDatabase(omakadeDatabasePath, QStringLiteral("Dolphin cache unavailable")) &&
      ensureSchema()) {
    loadDatabase();
    loadSourceState(QStringLiteral("dolphin"), QStringLiteral("Loaded cached Dolphin games"));
    if (m_lastScan > 0 || !m_detectedPaths.isEmpty() || !m_errorText.isEmpty()) {
      m_detected = !m_detectedPaths.isEmpty() || DolphinScanner::dolphinInstalled();
    }
  }
}

DolphinGameModel::~DolphinGameModel() {
  flushCoverWrites();
  if (m_scanWatcher.isRunning()) {
    m_scanWatcher.waitForFinished();
  }
}

int DolphinGameModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant DolphinGameModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size()) {
    return {};
  }
  return valueForRole(m_games.at(index.row()), role);
}

void DolphinGameModel::toggleFavorite(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("dolphin_games"), QStringLiteral("game_id"),
               QStringLiteral("favorite"), m_games[row].dolphin.gameId, m_games[row].favorite,
               GameRoles::Favorite);
  }
}

void DolphinGameModel::toggleHidden(int row) {
  if (row >= 0 && row < m_games.size()) {
    toggleFlag(row, QStringLiteral("dolphin_games"), QStringLiteral("game_id"),
               QStringLiteral("hidden"), m_games[row].dolphin.gameId, m_games[row].hidden,
               GameRoles::Hidden);
  }
}

void DolphinGameModel::refresh() {
  if (m_scanWatcher.isRunning()) {
    return;
  }
  m_scanning = true;
  const QStringList roots = DolphinScanner::discoverRoots();
  setStatus(QStringLiteral("Scanning Dolphin library"));
  m_scanWatcher.setFuture(QtConcurrent::run([roots] { return DolphinScanner::scan(roots, {}, true); }));
}

void DolphinGameModel::refreshFromRoots(const QStringList& roots, const QStringList& folders) {
  applyScan(DolphinScanner::scan(roots, folders, false));
}

QString DolphinGameModel::coverCachePath(const QString& discId) {
  static const QRegularExpression valid(QStringLiteral("^[A-Z0-9]{6}$"));
  if (!valid.match(discId).hasMatch()) {
    return {};
  }
  return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
         QStringLiteral("/omakade/covers/gametdb/") + discId + QStringLiteral(".png");
}

// The same GameTDB endpoint Dolphin uses for its own cover downloads. The
// fourth character of a disc id is its region.
QString DolphinGameModel::gameTdbCoverUrl(const QString& discId) {
  if (coverCachePath(discId).isEmpty()) {
    return {};
  }
  QString region = QStringLiteral("US");
  switch (discId.at(3).toLatin1()) {
  case 'J': region = QStringLiteral("JA"); break;
  case 'K': region = QStringLiteral("KO"); break;
  case 'P': case 'D': case 'F': case 'I': case 'S': case 'X': case 'Y': region = QStringLiteral("EN"); break;
  default: break;
  }
  return QStringLiteral("https://art.gametdb.com/wii/cover/%1/%2.png").arg(region, discId);
}

void DolphinGameModel::requestCover(const QString& appId) {
  for (const Game& game : m_games) {
    if (game.dolphin.gameId != appId) {
      continue;
    }
    const QString discId = game.dolphin.discId;
    if (!game.dolphin.coverPath.isEmpty() || m_pendingCovers.contains(appId) ||
        m_failedCovers.contains(appId) || coverCachePath(discId).isEmpty()) {
      return;
    }
    const QString cached = coverCachePath(discId);
    if (QFileInfo::exists(cached)) {
      applyCover(appId, cached);
      return;
    }
    const QFileInfo missing(cached + QStringLiteral(".missing"));
    if (missing.exists() && missing.lastModified().daysTo(QDateTime::currentDateTime()) < 7) {
      m_failedCovers.insert(appId);
      return;
    }
    m_pendingCovers.insert(appId);
    fetchCover(&m_network, QUrl(gameTdbCoverUrl(discId)), cached, this, [this, appId, cached](bool saved) {
      m_pendingCovers.remove(appId);
      if (saved) {
        QFile::remove(cached + QStringLiteral(".missing"));
        applyCover(appId, cached);
        return;
      }
      m_failedCovers.insert(appId);
      QDir().mkpath(QFileInfo(cached).absolutePath());
      QFile marker(cached + QStringLiteral(".missing"));
      if (marker.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        marker.close();
      }
    });
    return;
  }
}

void DolphinGameModel::fetchCover(QNetworkAccessManager* network, const QUrl& url,
                                  const QString& cachePath, QObject* context,
                                  std::function<void(bool)> done) {
  QNetworkRequest request{url};
  request.setTransferTimeout(8000);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
  QNetworkReply* reply = network->get(request);
  auto buffer = std::make_shared<QByteArray>();
  auto tooLarge = std::make_shared<bool>(false);
  // Reads the body as it arrives and gives up as soon as it passes the cap, so an endless or
  // oversized response is never held in memory.
  const auto take = [reply, buffer, tooLarge] {
    if (*tooLarge) {
      return;
    }
    buffer->append(reply->read(kMaximumCoverBytes - buffer->size() + 1));
    if (buffer->size() > kMaximumCoverBytes) {
      *tooLarge = true;
      reply->abort();
    }
  };
  connect(reply, &QNetworkReply::metaDataChanged, context, [reply, tooLarge] {
    bool known = false;
    const qint64 length = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&known);
    if (known && length > kMaximumCoverBytes && !*tooLarge) {
      *tooLarge = true;
      reply->abort();
    }
  });
  connect(reply, &QNetworkReply::readyRead, context, take);
  connect(reply, &QNetworkReply::finished, context, [reply, buffer, tooLarge, take, cachePath, done] {
    take();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool valid = !*tooLarge && reply->error() == QNetworkReply::NoError && status == 200 &&
                       decodesAsCover(*buffer);
    reply->deleteLater();
    bool saved = false;
    if (valid) {
      QDir().mkpath(QFileInfo(cachePath).absolutePath());
      QSaveFile file(cachePath);
      saved = file.open(QIODevice::WriteOnly) && file.write(*buffer) == buffer->size() && file.commit();
    }
    done(saved);
  });
}

void DolphinGameModel::applyCover(const QString& gameId, const QString& path) {
  for (int row = 0; row < m_games.size(); ++row) {
    if (m_games.at(row).dolphin.gameId != gameId) {
      continue;
    }
    m_games[row].dolphin.coverPath = path;
    m_pendingCoverWrites.insert(gameId, path);
    if (!m_coverWriteTimer.isActive()) {
      m_coverWriteTimer.start();
    }
    emit dataChanged(index(row), index(row), {GameRoles::CoverPath});
    return;
  }
}

void DolphinGameModel::flushCoverWrites() {
  if (m_pendingCoverWrites.isEmpty() || !m_database.isOpen()) {
    m_pendingCoverWrites.clear();
    return;
  }
  const QHash<QString, QString> pending = m_pendingCoverWrites;
  m_pendingCoverWrites.clear();
  if (!m_database.transaction()) {
    return;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("UPDATE dolphin_games SET cover_path = ? WHERE game_id = ?"));
  for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
    query.addBindValue(it.value());
    query.addBindValue(it.key());
    query.exec();
  }
  m_database.commit();
}

bool DolphinGameModel::ensureSchema() {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS dolphin_games (game_id TEXT PRIMARY KEY, name TEXT NOT NULL, "
          "path TEXT, disc_id TEXT, cover_path TEXT, platform TEXT NOT NULL DEFAULT 'GameCube', flatpak INTEGER NOT NULL "
          "DEFAULT 0, flatpak_app_id TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT "
          "0, hidden INTEGER NOT NULL DEFAULT 0, observed_at INTEGER NOT NULL)"))) {
    setStatus(QStringLiteral("Could not initialize Dolphin cache"), query.lastError().text());
    return false;
  }
  return ensureSourceStateTable(QStringLiteral("Could not initialize Dolphin cache"));
}

void DolphinGameModel::loadDatabase() {
  QVector<Game> loaded;
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT game_id, name, path, disc_id, cover_path, platform, flatpak, "
          "flatpak_app_id, favorite, hidden FROM dolphin_games WHERE observed_at > 0 ORDER BY "
          "name COLLATE NOCASE"))) {
    setStatus(QStringLiteral("Could not load cached Dolphin games"), query.lastError().text());
    return;
  }
  while (query.next()) {
    DolphinGameRecord record{.gameId = query.value(0).toString(),
                             .discId = query.value(3).toString(),
                             .title = query.value(1).toString(),
                             .path = query.value(2).toString(),
                             .platform = query.value(5).toString(),
                             .coverPath = query.value(4).toString(),
                             .flatpak = query.value(6).toBool(),
                             .flatpakAppId = query.value(7).toString()};
    loaded.append({.dolphin = record,
                   .favorite = query.value(8).toBool(),
                   .hidden = query.value(9).toBool(),
                   .accentStart = GameModelUtils::accentColorFor(record.gameId, 0),
                   .accentEnd = GameModelUtils::accentColorFor(record.gameId, 1)});
  }
  beginResetModel();
  m_games = loaded;
  endResetModel();
}

void DolphinGameModel::applyScan(const DolphinScanResult& result) {
  m_detected = !result.roots.isEmpty() || DolphinScanner::dolphinInstalled();
  if (result.incomplete || (!m_detected && !m_games.isEmpty())) {
    setStatus(QStringLiteral("Dolphin scan interrupted; kept the cached library"),
              result.warnings.join(QLatin1Char('\n')));
    return;
  }
  if (!m_database.transaction()) {
    setStatus(QStringLiteral("Could not update Dolphin games"), m_database.lastError().text());
    return;
  }
  const qint64 scanTimestamp = QDateTime::currentSecsSinceEpoch();
  QSqlQuery query(m_database);
  bool okay = query.exec(QStringLiteral("UPDATE dolphin_games SET observed_at = 0"));
  for (const DolphinGameRecord& game : result.games) {
    query.prepare(QStringLiteral(
        "INSERT INTO dolphin_games(game_id, name, path, disc_id, cover_path, platform, "
        "flatpak, flatpak_app_id, observed_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, strftime('%s', "
        "'now')) ON CONFLICT(game_id) DO UPDATE SET name = excluded.name, path = excluded.path, "
        "disc_id = excluded.disc_id, cover_path = CASE WHEN excluded.cover_path = '' THEN "
        "dolphin_games.cover_path ELSE excluded.cover_path END, platform = excluded.platform, "
        "flatpak = excluded.flatpak, flatpak_app_id = excluded.flatpak_app_id, observed_at = "
        "excluded.observed_at"));
    query.addBindValue(game.gameId);
    query.addBindValue(game.title);
    query.addBindValue(game.path);
    query.addBindValue(game.discId);
    query.addBindValue(game.coverPath.isNull() ? QStringLiteral("") : game.coverPath);
    query.addBindValue(game.platform);
    query.addBindValue(game.flatpak);
    query.addBindValue(game.flatpakAppId.isNull() ? QStringLiteral("") : game.flatpakAppId);
    okay = okay && query.exec();
  }
  okay = okay && saveSourceState(query, QStringLiteral("dolphin"), scanTimestamp, result.warnings,
                                 result.roots);
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    setStatus(QStringLiteral("Could not update Dolphin games"), query.lastError().text());
    return;
  }
  loadDatabase();
  m_detectedPaths = result.roots + result.folders;
  m_lastScan = scanTimestamp;
  setStatus(m_detected ? QStringLiteral("Imported %1 Dolphin game(s)").arg(result.games.size())
                       : QStringLiteral("Dolphin was not found"),
            result.warnings.join(QLatin1Char('\n')));
}

QVariant DolphinGameModel::valueForRole(const Game& game, int role) const {
  if (const QVariant playtime =
          GameModelUtils::trackedPlaytimeRole(m_playSessions, game.dolphin.path, role);
      playtime.isValid()) {
    return playtime;
  }
  switch (role) {
  case GameRoles::Title:
    return game.dolphin.title;
  case GameRoles::Subtitle:
    return QStringLiteral("Dolphin · %1").arg(game.dolphin.platform);
  case GameRoles::Description:
    return QStringLiteral("%1 disc launched through Dolphin.").arg(game.dolphin.platform);
  case GameRoles::Progress:
  case GameRoles::AchievementsUnlocked:
  case GameRoles::AchievementsTotal:
  case GameRoles::Year:
    return 0;
  case GameRoles::Favorite:
    return game.favorite;
  case GameRoles::AccentStart:
    return game.accentStart;
  case GameRoles::AccentEnd:
    return game.accentEnd;
  case GameRoles::CoverMark:
    return game.dolphin.title.left(1).toUpper();
  case GameRoles::AppId:
    return game.dolphin.gameId;
  case GameRoles::CoverPath:
    return GameModelUtils::localFileUrl(game.dolphin.coverPath);
  case GameRoles::System:
    return game.dolphin.platform.compare(QStringLiteral("Wii"), Qt::CaseInsensitive) == 0
               ? QStringLiteral("wii")
               : QStringLiteral("gamecube");
  case GameRoles::HeroPath:
  case GameRoles::LogoPath:
    return QString{};
  case GameRoles::InstallPath:
  case GameRoles::LaunchTarget:
    return game.dolphin.path;
  case GameRoles::Source:
    return QStringLiteral("Dolphin");
  case GameRoles::Runner:
    return game.dolphin.flatpakAppId;
  case GameRoles::Flatpak:
    return game.dolphin.flatpak;
  case GameRoles::Hidden:
    return game.hidden;
  default:
    return {};
  }
}
