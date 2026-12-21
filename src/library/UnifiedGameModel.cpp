#include "metadata/GameMetadata.h"
#include "launch/GameLauncher.h"
#include "library/UnifiedGameModel.h"

#include "library/CachedGameModel.h"

#include "library/DatabaseTuning.h"
#include "library/PersonalDataRules.h"

#include "library/GameRoles.h"
#include "library/ManualGameModel.h"

#include <QCryptographicHash>
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QtConcurrent>

#include <algorithm>
#include <utility>

namespace {
constexpr qint64 kMaximumArtworkBytes = 32 * 1024 * 1024;
constexpr qint64 kMaximumArtworkPixels = 64 * 1024 * 1024;

QString runnerFor(const QModelIndex& game) {
  const QString runner = game.data(GameRoles::Runner).toString();
  return runner.isNull() ? QStringLiteral("") : runner;
}

QString normalizedStatus(const QString& status) {
  const QString value = status.trimmed().toLower();
  static const QSet<QString> allowed = {QString{}, QStringLiteral("backlog"),
                                        QStringLiteral("playing"), QStringLiteral("completed"),
                                        QStringLiteral("abandoned")};
  return allowed.contains(value) ? value : QString{};
}

QStringList normalizedTags(const QString& input) {
  QStringList result;
  for (QString tag : input.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
    tag = tag.trimmed().simplified().left(32);
    if (tag.isEmpty()) {
      continue;
    }
    const bool duplicate = std::any_of(result.cbegin(), result.cend(), [&tag](const QString& item) {
      return item.compare(tag, Qt::CaseInsensitive) == 0;
    });
    if (!duplicate) {
      result.append(tag);
    }
    if (result.size() == 20) {
      break;
    }
  }
  return result;
}

QString normalizedCollectionName(const QString& input) {
  QString name = input.trimmed().simplified();
  if (name.isEmpty() || name.size() > 48) {
    return {};
  }
  if (PersonalDataRules::hasControlCharacters(name)) {
    return {};
  }
  return name;
}

} // namespace

UnifiedGameModel::UnifiedGameModel(const QString& databasePath, QObject* parent)
    : QAbstractListModel(parent),
      m_connectionName(QStringLiteral("omakade-artwork-%1").arg(QUuid::createUuid().toString())) {
  connect(this, &QAbstractItemModel::dataChanged, this,
          [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
    if (roles.isEmpty() || roles.contains(GameRoles::Title) || roles.contains(GameRoles::System) ||
        roles.contains(GameRoles::IsPortal) || roles.contains(GameRoles::Source) ||
        roles.contains(GameRoles::Hidden) || roles.contains(GameRoles::Linked) ||
        roles.contains(GameRoles::LinkedSources) || roles.contains(GameRoles::NeedsIdentification) ||
        roles.contains(GameRoles::ReviewReasons) || roles.contains(GameRoles::ReasonDetails))
      m_reviewIndexDirty = true;
  });
  connect(this, &QAbstractItemModel::modelReset, this, [this] { m_reviewIndexDirty = true; });
  connect(this, &QAbstractItemModel::rowsInserted, this, [this] { m_reviewIndexDirty = true; });
  connect(&m_diskUsage, &DiskUsageScanner::sizesUpdated, this, [this](const QStringList& keys) {
    QSet<int> affectedRows;
    for (const QString& key : keys) {
      const int row = m_unifiedIndexForKey.value(key, -1);
      if (row >= 0 && row < m_rows.size()) affectedRows.insert(row);
      const QString group = m_groupForGame.value(key);
      if (!group.isEmpty()) {
        const int gRow = m_unifiedIndexForGroup.value(group, -1);
        if (gRow >= 0 && gRow < m_rows.size()) affectedRows.insert(gRow);
      }
    }
    for (const int row : affectedRows) {
      emit dataChanged(index(row), index(row),
                       {GameRoles::InstallBytes, GameRoles::InstallSizeText});
    }
  });
  connect(this, &QAbstractItemModel::rowsRemoved, this, [this] { m_reviewIndexDirty = true; });
  m_reviewAvailabilityTimer.setSingleShot(true);
  m_reviewAvailabilityTimer.setInterval(500);
  connect(&m_reviewAvailabilityTimer, &QTimer::timeout, this,
          &UnifiedGameModel::startReviewAvailability);
  connect(&m_reviewAvailabilityWatcher,
          &QFutureWatcher<ReviewAvailability::Evaluation>::finished, this,
          &UnifiedGameModel::applyReviewAvailability);
  if (!databasePath.isEmpty()) {
    openArtworkDatabase(databasePath);
  }
}

UnifiedGameModel::~UnifiedGameModel() {
  if (m_database.isValid()) {
    m_database.close();
    m_database = {};
    QSqlDatabase::removeDatabase(m_connectionName);
  }
}

void UnifiedGameModel::addSourceModel(QAbstractItemModel* model) {
  if (model == nullptr || m_models.contains(model)) {
    return;
  }
  m_models.append(model);
  rebuildRows();

  const int statusSignal = model->metaObject()->indexOfSignal("statusChanged()");
  if (statusSignal >= 0)
    connect(model, SIGNAL(statusChanged()), this, SLOT(refreshSourceErrors()));
  connect(model, &QAbstractItemModel::modelReset, this, &UnifiedGameModel::rebuildRows);
  connect(model, &QAbstractItemModel::rowsInserted, this, &UnifiedGameModel::rebuildRows);
  connect(model, &QAbstractItemModel::rowsRemoved, this, &UnifiedGameModel::rebuildRows);
  connect(model, &QAbstractItemModel::dataChanged, this,
          [this, model](const QModelIndex& topLeft, const QModelIndex& bottomRight,
                        const QList<int>& roles) {
            const QList<int> availabilityRoles{GameRoles::Source, GameRoles::Runner, GameRoles::AppId,
                                               GameRoles::System, GameRoles::InstallPath,
                                               GameRoles::LaunchTarget, GameRoles::Flatpak,
                                               GameRoles::Installed};
            if (roles.isEmpty() || std::any_of(roles.cbegin(), roles.cend(),
                                               [&availabilityRoles](int role) {
                                                 return availabilityRoles.contains(role);
                                               }))
              scheduleReviewAvailability(true);
            // Forward only the affected rows so the proxy does not re-filter and re-sort the
            // whole library for every cover download or favorite toggle.
            if (!topLeft.isValid() || !bottomRight.isValid()) {
              if (!m_rows.isEmpty()) {
                emit dataChanged(index(0), index(m_rows.size() - 1));
              }
              return;
            }
            auto forwardedRoles = roles;
            if (!roles.isEmpty() &&
                (roles.contains(GameRoles::Hours) || roles.contains(GameRoles::PlaytimeSeconds))) {
              for (int role :
                   {GameRoles::Hours, GameRoles::PlaytimeSeconds, GameRoles::PlaytimeText})
                if (!forwardedRoles.contains(role))
                  forwardedRoles.append(role);
            }
            // Look the changed rows up instead of walking the library, so a pass of N cover
            // downloads stays linear.
            const auto direct = m_unifiedRowsForSource.constFind(model);
            QList<int> changedRows;
            for (int row = topLeft.row(); row <= bottomRight.row(); ++row) {
              if (direct != m_unifiedRowsForSource.cend() && row >= 0 && row < direct->size() &&
                  direct->at(row) >= 0)
                changedRows.append(direct->at(row));
              const QString groupId = m_groupForGame.value(gameKey({.model = model, .row = row}));
              if (!groupId.isEmpty()) {
                const int groupRow = m_unifiedIndexForGroup.value(groupId, -1);
                if (groupRow >= 0)
                  changedRows.append(groupRow);
              }
            }
            if (changedRows.isEmpty())
              return;
            std::sort(changedRows.begin(), changedRows.end());
            int first = changedRows.constFirst();
            int last = first;
            for (const int row : std::as_const(changedRows)) {
              if (row > last + 1) {
                emit dataChanged(index(first), index(last), forwardedRoles);
                first = row;
              }
              last = row;
            }
            emit dataChanged(index(first), index(last), forwardedRoles);
          });
}

void UnifiedGameModel::refreshSourceErrors() {
  QHash<QString, QString> errors;
  QHash<QString, QAbstractItemModel*> modelForSource;
  for (QAbstractItemModel* model : m_models) {
    const QString error = model->property("errorText").toString().trimmed();
    for (const QString& source : m_sourcesForModel.value(model)) {
      modelForSource.insert(source, model);
      if (!error.isEmpty())
        errors.insert(source, error);
    }
  }
  const bool errorsChanged = errors != m_sourceErrors;
  m_modelForSource = std::move(modelForSource);
  if (!errorsChanged)
    return;
  m_sourceErrors = std::move(errors);
  scheduleReviewAvailability(true);
}

void UnifiedGameModel::setLaunchSetups(const QHash<QString,QVariantMap>& setups) {
  if (m_launchSetups == setups)
    return;
  m_launchSetups = setups;
  if (!m_rows.isEmpty())
    emit dataChanged(index(0), index(m_rows.size() - 1), {GameRoles::InstallPath});
  scheduleReviewAvailability(true);
}
void UnifiedGameModel::setReviewPlanContext(const QString& rommRoot, bool preferStandaloneEmulators) {
  if (m_reviewRommRoot == rommRoot &&
      m_reviewPreferStandaloneEmulators == preferStandaloneEmulators)
    return;
  m_reviewRommRoot = rommRoot;
  m_reviewPreferStandaloneEmulators = preferStandaloneEmulators;
  scheduleReviewAvailability(true);
}
bool UnifiedGameModel::refreshSource(const QString& source) {
  auto* model = m_modelForSource.value(source, nullptr);
  if (!model) return false;
  m_diskUsage.invalidate();
  emit diskUsageInvalidated();
  return QMetaObject::invokeMethod(model, "refresh");
}
QStringList UnifiedGameModel::reviewKeysUnderPath(const QString& path) const {
  QStringList keys;
  const QString root = QDir::cleanPath(path);
  if (root.isEmpty())
    return keys;
  QSet<QString> seen;
  for (QAbstractItemModel* model : m_models) {
    for (int row = 0; row < model->rowCount(); ++row) {
      const SourceRow source{.model = model, .row = row};
      if (!sourceEnabled(source))
        continue;
      const QString key = gameKey(source);
      if (key.isEmpty() || seen.contains(key))
        continue;
      const QModelIndex index = model->index(row, 0);
      QVariantMap installation{{QStringLiteral("source"), index.data(GameRoles::Source)},
                               {QStringLiteral("runner"), index.data(GameRoles::Runner)},
                               {QStringLiteral("appId"), index.data(GameRoles::AppId)},
                               {QStringLiteral("system"), index.data(GameRoles::System)},
                               {QStringLiteral("installPath"), index.data(GameRoles::InstallPath)},
                               {QStringLiteral("launchTarget"), index.data(GameRoles::LaunchTarget)},
                               {QStringLiteral("flatpak"), index.data(GameRoles::Flatpak)}};
      const QVariantMap setup = m_launchSetupResolver ? m_launchSetupResolver(installation)
                                                       : m_launchSetups.value(key);
      const QString effective = GameLauncher::effectivePath(installation, setup);
      if (effective == root || effective.startsWith(root + QLatin1Char('/'))) {
        seen.insert(key);
        keys.append(key);
      }
    }
  }
  return keys;
}
void UnifiedGameModel::recheckAvailability(const QStringList& keys) {
  // A source that reports a game's library drive as disconnected only sees it come back when
  // it rescans, so ask that source to rescan.
  QSet<QAbstractItemModel*> rescan;
  for (const QString& key : keys) {
    const SourceRow source = sourceForKey(key);
    if (source.model == nullptr)
      continue;
    for (const SourceRow& member : groupRows(source)) {
      if (member.model->index(member.row, 0).data(GameRoles::StorageUnavailable).toBool())
        rescan.insert(member.model);
    }
  }
  for (QAbstractItemModel* model : std::as_const(rescan))
    QMetaObject::invokeMethod(model, "refresh");
  scheduleReviewAvailability(keys.isEmpty(), keys);
}
void UnifiedGameModel::setSourceEnabled(const QString& source, bool enabled) {
  if (enabled == !m_disabledSources.contains(source))
    return;
  if (enabled)
    m_disabledSources.remove(source);
  else
    m_disabledSources.insert(source);

  // This index includes disabled rows and the source reported by each console card.
  // Pending registration or row changes are already covered by the deferred rebuild.
  if (m_rebuildPending)
    return;
  if (m_modelForSource.contains(source))
    rebuildRows();
  else
    refreshSourceErrors();
}

void UnifiedGameModel::scheduleReviewAvailability(bool all, const QStringList& keys) {
  ++m_reviewGeneration;
  QSet<QString> invalidated;
  if (all || m_reviewFullPending) {
    m_reviewFullPending = true;
    m_reviewTargetKeys.clear();
    for (auto it = m_reviewAvailability.cbegin(); it != m_reviewAvailability.cend(); ++it)
      invalidated.insert(it.key());
    m_reviewAvailability.clear();
  } else {
    for (const QString& key : keys) {
      const SourceRow source = sourceForKey(key);
      if (source.model == nullptr) {
        m_reviewTargetKeys.insert(key);
        continue;
      }
      const QString group = m_groupForGame.value(key);
      if (group.isEmpty())
        m_reviewTargetKeys.insert(key);
      else
        for (const SourceRow& member : m_rowsForGroup.value(group))
          m_reviewTargetKeys.insert(gameKey(member));
    }
    for (const QString& key : m_reviewTargetKeys) {
      if (m_reviewAvailability.remove(key) > 0)
        invalidated.insert(key);
    }
  }
  notifyReviewRows(invalidated);
  m_reviewAvailabilityTimer.start();
}

QVector<ReviewAvailability::Entry> UnifiedGameModel::reviewAvailabilitySnapshot(
    const QSet<QString>& keys) const {
  QVector<ReviewAvailability::Entry> snapshot;
  QSet<QString> included;
  for (QAbstractItemModel* model : m_models) {
    for (int row = 0; row < model->rowCount(); ++row) {
      const SourceRow source{.model = model, .row = row};
      if (!sourceEnabled(source))
        continue;
      const QModelIndex index = model->index(row, 0);
      if (!index.isValid() || index.data(GameRoles::IsPortal).toBool())
        continue;
      const QString key = gameKey(source);
      if (key.isEmpty() || included.contains(key) || (!keys.isEmpty() && !keys.contains(key)))
        continue;
      included.insert(key);
      const QVariantMap installation{{QStringLiteral("source"), index.data(GameRoles::Source)},
                                     {QStringLiteral("runner"), index.data(GameRoles::Runner)},
                                     {QStringLiteral("appId"), index.data(GameRoles::AppId)},
                                     {QStringLiteral("system"), index.data(GameRoles::System)},
                                     {QStringLiteral("installPath"), index.data(GameRoles::InstallPath)},
                                     {QStringLiteral("launchTarget"), index.data(GameRoles::LaunchTarget)},
                                     {QStringLiteral("flatpak"), index.data(GameRoles::Flatpak)}};
      const QVariantMap setup = m_launchSetupResolver ? m_launchSetupResolver(installation)
                                                        : m_launchSetups.value(key);
      ReviewAvailability::Entry entry;
      entry.key = key;
      entry.source = index.data(GameRoles::Source).toString();
      entry.setup = setup;
      entry.installation = installation;
      entry.path = GameLauncher::effectivePath(installation, setup);
      entry.sourceError = m_sourceErrors.value(entry.source);
      entry.emulator = GameLauncher::isEmulatorSourceName(entry.source);
      entry.manual = GameLauncher::storesLaunchCommand(entry.source);
      const QVariant installed = index.data(GameRoles::Installed);
      entry.installedKnown = installed.isValid();
      entry.installed = installed.toBool();
      entry.storageUnavailable = index.data(GameRoles::StorageUnavailable).toBool();
      entry.mode = setup.value(QStringLiteral("mode"), QStringLiteral("Automatic")).toString();
      entry.route = entry.mode == QStringLiteral("Automatic")
                        ? GameLauncher::routeForReview(installation) : entry.mode;
      entry.core = setup.value(QStringLiteral("core")).toString();
      if (entry.core.isEmpty() && GameLauncher::routeForReview(installation) == QStringLiteral("RetroArch"))
        entry.core = installation.value(QStringLiteral("launchTarget")).toString();
      entry.flatpak = setup.contains(QStringLiteral("flatpak"))
                          ? setup.value(QStringLiteral("flatpak")).toBool()
                          : installation.value(QStringLiteral("flatpak")).toBool();
      entry.system = installation.value(QStringLiteral("system")).toString();
      entry.rommRoot = m_reviewRommRoot;
      entry.preferStandaloneEmulators = m_reviewPreferStandaloneEmulators;
      snapshot.append(std::move(entry));
    }
  }
  return snapshot;
}

void UnifiedGameModel::startReviewAvailability() {
  if (m_reviewAvailabilityWatcher.isRunning()) {
    m_reviewQueued = true;
    return;
  }
  const QSet<QString> targets = m_reviewFullPending ? QSet<QString>{} : m_reviewTargetKeys;
  m_runningReviewFull = m_reviewFullPending;
  m_runningReviewTargets = targets;
  m_reviewFullPending = false;
  m_reviewTargetKeys.clear();
  const auto snapshot = reviewAvailabilitySnapshot(targets);
  m_runningReviewGeneration = m_reviewGeneration;
  m_reviewAvailabilityWatcher.setFuture(QtConcurrent::run([snapshot] {
    QElapsedTimer timer;
    timer.start();
    const auto available = [](const QString& path) { return GameLauncher::contentAvailable(path); };
    const auto missingAncestor = [](const QString& path) {
      return ReviewAvailability::firstMissingAncestor(path);
    };
    const auto plan = [](const ReviewAvailability::Entry& entry) {
      const QVariantMap result = GameLauncher::reviewPlan(
          entry.installation, entry.setup, entry.rommRoot, entry.preferStandaloneEmulators, true);
      return ReviewAvailability::Plan{result.value(QStringLiteral("error")).toString(),
                                       result.value(QStringLiteral("errorCategory")).toString()};
    };
    ReviewAvailability::Evaluation evaluation;
    evaluation.results = ReviewAvailability::evaluate(snapshot, available, missingAncestor, plan);
    evaluation.elapsedMs = timer.elapsed();
    evaluation.entryCount = static_cast<int>(snapshot.size());
    return evaluation;
  }));
}

void UnifiedGameModel::applyReviewAvailability() {
  const ReviewAvailability::Evaluation evaluation = m_reviewAvailabilityWatcher.result();
  if (m_runningReviewGeneration == m_reviewGeneration) {
    m_lastReviewAvailabilityElapsedMs = evaluation.elapsedMs;
    m_lastReviewAvailabilityEntryCount = evaluation.entryCount;
    QSet<QString> changed;
    for (const auto& result : evaluation.results) {
      const auto previous = m_reviewAvailability.constFind(result.key);
      if (previous == m_reviewAvailability.cend() || previous.value() != result)
        changed.insert(result.key);
      m_reviewAvailability.insert(result.key, result);
    }
    notifyReviewRows(changed);
  } else if (m_runningReviewFull) {
    m_reviewFullPending = true;
  } else {
    m_reviewTargetKeys.unite(m_runningReviewTargets);
  }
  m_runningReviewFull = false;
  m_runningReviewTargets.clear();
  if (m_reviewQueued || m_reviewFullPending || !m_reviewTargetKeys.isEmpty()) {
    m_reviewQueued = false;
    m_reviewAvailabilityTimer.start(500);
  }
}

void UnifiedGameModel::notifyReviewRows(const QSet<QString>& keys) {
  QSet<int> affectedRows;
  for (const QString& key : keys) {
    const auto row = m_unifiedIndexForKey.constFind(key);
    if (row != m_unifiedIndexForKey.cend())
      affectedRows.insert(row.value());
  }
  if (affectedRows.isEmpty())
    return;
  QList<int> rows = affectedRows.values();
  std::sort(rows.begin(), rows.end());
  const QList<int> roles{GameRoles::Installed, GameRoles::ReviewReasons, GameRoles::ReasonDetails};
  int first = rows.first();
  int last = first;
  for (int index = 1; index < rows.size(); ++index) {
    if (rows.at(index) == last + 1) {
      last = rows.at(index);
      continue;
    }
    emit dataChanged(this->index(first), this->index(last), roles);
    first = last = rows.at(index);
  }
  emit dataChanged(this->index(first), this->index(last), roles);
}

int UnifiedGameModel::rowCount(const QModelIndex& parent) const {
  if (parent.isValid()) {
    return 0;
  }
  return m_rows.size();
}

QVariant UnifiedGameModel::data(const QModelIndex& index, int role) const {
  const SourceRow source = mapRow(index.row());
  if (source.model == nullptr) {
    return {};
  }
  if (role == GameRoles::InstallPath) {
    const auto path=m_launchSetups.value(gameKey(source)).value("path").toString();
    if(!path.isEmpty()) return path;
  }
  if (role == GameRoles::MetadataKey) return gameKey(source);
  // Only Game Vibes says this; every other source's games take any input.
  if (role == GameRoles::KeyboardOnly)
    return source.model->index(source.row, 0).data(role).toBool();
  if (role == GameRoles::NeedsIdentification) {
    const auto metadata = m_metadata ? m_metadata->entry(gameKey(source)) : QVariantMap{};
    const auto sourceIndex = source.model->index(source.row, 0);
    return !sourceIndex.data(GameRoles::IsPortal).toBool() &&
           !GameMetadata::platformIds(sourceIndex.data(GameRoles::System).toString()).isEmpty() &&
           !metadata.value("rejected").toBool() &&
           (metadata.value("igdbId").toLongLong() <= 0 || metadata.value("identityAmbiguous").toBool());
  }
  if (role == GameRoles::Genres || role == GameRoles::Year) {
    const auto metadata = m_metadata ? m_metadata->entry(gameKey(source)) : QVariantMap{};
    const bool confirmed =
        !metadata.value("identityAmbiguous").toBool() && !metadata.value("rejected").toBool();
    if (role == GameRoles::Genres)
      return confirmed ? metadata.value("genres", QStringList{}) : QVariant(QStringList{});
    if (confirmed && metadata.value("year").toInt() > 0)
      return metadata.value("year");
    return source.model->data(source.model->index(source.row, 0), role);
  }

  if (role == GameRoles::Rating || role == GameRoles::RatingCount || role == GameRoles::Popularity) {
    const auto metadata = m_metadata ? m_metadata->entry(gameKey(source)) : QVariantMap{};
    return metadata.value(role == GameRoles::Rating ? "rating" : role == GameRoles::Popularity ? "popularity" : "ratingCount", role == GameRoles::RatingCount ? 0 : -1);
  }
  switch (role) {
  case GameRoles::Linked:
  case GameRoles::LinkedSources:
  case GameRoles::CompletionStatus:
  case GameRoles::Tags:
  case GameRoles::Collections:
  case GameRoles::Favorite:
  case GameRoles::Hidden:
  case GameRoles::Recent:
  case GameRoles::LastPlayed:
  case GameRoles::Hours:
  case GameRoles::PlaytimeSeconds:
  case GameRoles::PlaytimeText:
  case GameRoles::Installed:
  case GameRoles::Pinned:
  case GameRoles::ReviewReasons:
  case GameRoles::ReasonDetails:
  case GameRoles::InstallBytes:
  case GameRoles::InstallSizeText:
  case GameRoles::Note:
    break;
  case GameRoles::CoverPath:
  case GameRoles::CustomCover: {
    const QString override = m_coverOverrides.value(gameKey(source));
    if (role == GameRoles::CoverPath && !override.isEmpty() && QFileInfo::exists(override)) {
      return GameModelUtils::localFileUrl(override);
    }
    if (role == GameRoles::CustomCover) {
      return !override.isEmpty() && QFileInfo::exists(override);
    }
    if (m_metadata) {
      const QString portrait = m_metadata->entry(gameKey(source)).value("portrait").toString();
      if (!portrait.isEmpty() && QFileInfo::exists(portrait)) return GameModelUtils::localFileUrl(portrait);
    }
    const QString sourceCover = source.model->index(source.row, 0).data(role).toString();
    if (!sourceCover.isEmpty() && (!sourceCover.startsWith("file:") ||
        QFileInfo::exists(QUrl(sourceCover).toLocalFile()))) return sourceCover;
    if (m_metadata) {
      const auto metadata = m_metadata->entry(gameKey(source));
      const QString fallback = metadata.value("fallbackCover").toString();
      if (!metadata.value("identityAmbiguous").toBool() && !metadata.value("rejected").toBool() &&
          QFileInfo::exists(fallback)) return GameModelUtils::localFileUrl(fallback);
    }
    return QString{};
  }
  case GameRoles::SourceCoverPath:
    return source.model->index(source.row, 0).data(GameRoles::CoverPath);
  case GameRoles::HeroPath:
  case GameRoles::CustomHero:
  case GameRoles::LogoPath:
  case GameRoles::CustomLogo: {
    // Hero and logo overrides belong in the switch, not after it: every role that reaches the
    // grouped-member code below is listed above, so a role handled only there never runs.
    const bool hero = role == GameRoles::HeroPath || role == GameRoles::CustomHero;
    const QString override =
        hero ? m_heroOverrides.value(gameKey(source)) : m_logoOverrides.value(gameKey(source));
    const bool chosen = !override.isEmpty() && QFileInfo::exists(override);
    if (role == GameRoles::CustomHero || role == GameRoles::CustomLogo) {
      return chosen;
    }
    if (chosen) {
      return GameModelUtils::localFileUrl(override);
    }
    return source.model->index(source.row, 0).data(role);
  }
  default:
    return source.model->index(source.row, 0).data(role);
  }
  const QVector<SourceRow> members = groupRows(source);
  if (role == GameRoles::Linked) {
    return members.size() > 1;
  }
  if (role == GameRoles::Pinned) {
    for (const SourceRow& member : members) {
      if (m_organizationForGame.value(gameKey(member)).pinned) {
        return true;
      }
    }
    return false;
  }
  if (role == GameRoles::LinkedSources) {
    QStringList sources;
    for (const SourceRow& member : members) {
      const QString name = member.model->index(member.row, 0).data(GameRoles::Source).toString();
      if (!sources.contains(name)) {
        sources.append(name);
      }
    }
    return sources.join(QStringLiteral(" + "));
  }
  if (role == GameRoles::CompletionStatus) {
    for (const SourceRow& member : members) {
      const QString status = m_organizationForGame.value(gameKey(member)).status;
      if (!status.isEmpty()) {
        return status;
      }
    }
    return QString{};
  }
  if (role == GameRoles::Note) {
    for (const SourceRow& member : members) {
      const QString note = m_notesForGame.value(gameKey(member));
      if (!note.isEmpty()) {
        return note;
      }
    }
    return QString{};
  }
  if (role == GameRoles::InstallBytes || role == GameRoles::InstallSizeText) {
    qint64 bestBytes = -1;
    for (const SourceRow& member : members) {
      const qint64 b = m_diskUsage.bytesFor(gameKey(member));
      if (b > bestBytes) bestBytes = b;
    }
    if (role == GameRoles::InstallBytes) return bestBytes;
    return DiskUsageScanner::formatSize(bestBytes);
  }
  if (role == GameRoles::Tags || role == GameRoles::Collections) {
    QStringList values;
    for (const SourceRow& member : members) {
      const QStringList memberValues = role == GameRoles::Tags
                                           ? m_organizationForGame.value(gameKey(member)).tags
                                           : m_collectionsForGame.value(gameKey(member));
      for (const QString& value : memberValues) {
        if (std::none_of(values.cbegin(), values.cend(), [&value](const QString& item) {
              return item.compare(value, Qt::CaseInsensitive) == 0;
            })) {
          values.append(value);
        }
      }
    }
    values.sort(Qt::CaseInsensitive);
    return values;
  }
  if (role == GameRoles::Favorite || role == GameRoles::Hidden) {
    bool value = role == GameRoles::Hidden;
    for (const SourceRow& member : members) {
      const QString flag = role == GameRoles::Favorite ? QStringLiteral("favorite") : QStringLiteral("hidden");
      const auto overrides = m_userFlags.value(gameKey(member));
      const bool memberValue = overrides.contains(flag) ? overrides.value(flag).toBool()
          : member.model->index(member.row, 0).data(role).toBool();
      value = role == GameRoles::Hidden ? value && memberValue : value || memberValue;
    }
    return value;
  }
  if (role == GameRoles::Recent || role == GameRoles::LastPlayed) {
    qint64 lastPlayed = 0;
    for (const SourceRow& member : members) {
      const QModelIndex game = member.model->index(member.row, 0);
      lastPlayed = std::max(lastPlayed, game.data(GameRoles::LastPlayed).toLongLong());
      lastPlayed = std::max(lastPlayed, m_lastLaunchForGame.value(gameKey(member)));
    }
    return role == GameRoles::Recent ? lastPlayed > 0 : lastPlayed;
  }
  if (role == GameRoles::Hours || role == GameRoles::PlaytimeSeconds ||
      role == GameRoles::PlaytimeText) {
    qint64 seconds = 0;
    for (const SourceRow& member : members) {
      const auto index = member.model->index(member.row, 0);
      const auto precise = index.data(GameRoles::PlaytimeSeconds);
      seconds =
          std::max(seconds, precise.isValid() ? precise.toLongLong()
                                              : index.data(GameRoles::Hours).toLongLong() * 3600);
    }
    if (role == GameRoles::PlaytimeText)
      return GameRoles::formatPlaytime(seconds);
    return role == GameRoles::Hours ? seconds / 3600 : seconds;
  }
  if (role == GameRoles::Installed) {
    for (const SourceRow& member : members) {
      const QString key = gameKey(member);
      const auto availability = m_reviewAvailability.constFind(key);
      if (availability != m_reviewAvailability.cend() && availability->pathChecked) {
        if (availability->contentAvailable)
          return true;
        continue;
      }
      if (!m_launchSetups.value(key).value("path").toString().isEmpty())
        return true;
      const QVariant installed = member.model->index(member.row, 0).data(role);
      if (!installed.isValid() || installed.toBool())
        return true;
    }
    return false;
  }
  if (role == GameRoles::ReviewReasons)
    return reviewReasons(index.row());
  if (role == GameRoles::ReasonDetails)
    return reviewReasonDetails(index.row());
  return {};
}

QHash<int, QByteArray> UnifiedGameModel::roleNames() const {
  QHash<int, QByteArray> roles =
      m_models.isEmpty() ? QHash<int, QByteArray>{} : m_models.constFirst()->roleNames();
  roles.insert(GameRoles::PlaytimeSeconds, "playtimeSeconds");
  roles.insert(GameRoles::PlaytimeText, "playtimeText");
  roles.insert(GameRoles::MetadataKey, "metadataKey");
  roles.insert(GameRoles::NeedsIdentification, "needsIdentification");
  roles.insert(GameRoles::Genres, "genres");
  roles.insert(GameRoles::Rating, "rating");
  roles.insert(GameRoles::RatingCount, "ratingCount");
  roles.insert(GameRoles::Popularity, "popularity");
  roles.insert(GameRoles::ReviewReasons, "reviewReasons");
  roles.insert(GameRoles::ReasonDetails, "reasonDetails");
  roles.insert(GameRoles::CustomCover, "customCover");
  roles.insert(GameRoles::SourceCoverPath, "sourceCoverPath");
  roles.insert(GameRoles::CustomHero, "customHero");
  roles.insert(GameRoles::CustomLogo, "customLogo");
  roles.insert(GameRoles::Linked, "linked");
  roles.insert(GameRoles::LinkedSources, "linkedSources");
  roles.insert(GameRoles::CompletionStatus, "completionStatus");
  roles.insert(GameRoles::Tags, "tags");
  roles.insert(GameRoles::Collections, "collections");
  roles.insert(GameRoles::LaunchTarget, "launchTarget");
  roles.insert(GameRoles::Installed, "installed");
  roles.insert(GameRoles::System, "system");
  roles.insert(GameRoles::IsPortal, "isPortal");
  roles.insert(GameRoles::KeyboardOnly, "keyboardOnly");
  return roles;
}

void UnifiedGameModel::toggleFavorite(int row) {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr) {
    return;
  }
  const bool desired = !data(index(row), GameRoles::Favorite).toBool();
  for (const SourceRow& member : groupRows(source)) {
    if (member.model->index(member.row,0).data(GameRoles::Source).toString() == "RomM" || m_userFlags.value(gameKey(member)).contains("favorite")) {
      bulkOrganize({gameKey(source)}, {{"favorite", desired}});
      return;
    }
  }
  for (const SourceRow& member : groupRows(source)) {
    if (member.model->index(member.row, 0).data(GameRoles::Favorite).toBool() != desired) {
      QMetaObject::invokeMethod(member.model, "toggleFavorite", Q_ARG(int, member.row));
    }
  }
}

void UnifiedGameModel::toggleHidden(int row) {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr) {
    return;
  }
  const bool desired = !data(index(row), GameRoles::Hidden).toBool();
  for (const SourceRow& member : groupRows(source)) {
    if (member.model->index(member.row,0).data(GameRoles::Source).toString() == "RomM" || m_userFlags.value(gameKey(member)).contains("hidden")) {
      bulkOrganize({gameKey(source)}, {{"hidden", desired}});
      return;
    }
  }
  for (const SourceRow& member : groupRows(source)) {
    if (member.model->index(member.row, 0).data(GameRoles::Hidden).toBool() != desired) {
      QMetaObject::invokeMethod(member.model, "toggleHidden", Q_ARG(int, member.row));
    }
  }
}

QHash<QString, QString>* UnifiedGameModel::artworkOverrides(const QString& kind) {
  if (kind == QStringLiteral("cover")) return &m_coverOverrides;
  if (kind == QStringLiteral("hero")) return &m_heroOverrides;
  if (kind == QStringLiteral("logo")) return &m_logoOverrides;
  return nullptr;
}

void UnifiedGameModel::removeUnusedArtwork(const QString& path) {
  // Only remove files owned by this library, and never a file another slot uses.
  if (path.isEmpty() || QFileInfo(path).absolutePath() != QDir(m_artworkRoot).absolutePath()) return;
  for (const auto* overrides : {&m_coverOverrides, &m_heroOverrides, &m_logoOverrides}) {
    if (overrides->values().contains(path)) return;
  }
  QFile::remove(path);
}

bool UnifiedGameModel::setCustomCover(int row, const QUrl& sourceUrl) {
  return setCustomArtwork(row, QStringLiteral("cover"), sourceUrl);
}

bool UnifiedGameModel::resetCustomCover(int row) {
  return resetCustomArtwork(row, QStringLiteral("cover"));
}

bool UnifiedGameModel::setCustomArtwork(int row, const QString& kind, const QUrl& sourceUrl) {
  auto* overrides = artworkOverrides(kind);
  const SourceRow source = mapRow(row);
  if (!sourceUrl.scheme().isEmpty() && !sourceUrl.isLocalFile()) return false;
  const QString sourcePath = sourceUrl.isLocalFile() ? sourceUrl.toLocalFile() : sourceUrl.path(QUrl::FullyDecoded);
  if (!overrides || source.model == nullptr || !m_database.isOpen() ||
      !QDir::isAbsolutePath(sourcePath) || !sourceUrl.host().isEmpty()) return false;
  QFile input(sourcePath);
  if (!input.open(QIODevice::ReadOnly) || input.size() <= 0 || input.size() > kMaximumArtworkBytes)
    return false;
  QByteArray contents = input.read(kMaximumArtworkBytes + 1);
  if (contents.isEmpty() || contents.size() > kMaximumArtworkBytes) return false;
  QBuffer buffer(&contents);
  if (!buffer.open(QIODevice::ReadOnly)) return false;
  QImageReader reader(&buffer);
  const QSize size = reader.size();
  const QByteArray format = reader.format().toLower();
  const bool supported = format == "jpg" || format == "jpeg" || format == "png" || format == "webp";
  if (!supported || !size.isValid() || size.width() > 16384 || size.height() > 16384 ||
      static_cast<qint64>(size.width()) * size.height() > kMaximumArtworkPixels || reader.read().isNull())
    return false;
  const QString key = gameKey(source);
  if (key.isEmpty() || !QDir().mkpath(m_artworkRoot)) return false;
  const QString extension = format == "jpeg" ? QStringLiteral("jpg") : QString::fromLatin1(format);
  const QString digest = QString::fromLatin1(
      QCryptographicHash::hash(key.toUtf8() + kind.toUtf8() + contents, QCryptographicHash::Sha256).toHex());
  const QString destination = m_artworkRoot + QLatin1Char('/') + digest + QLatin1Char('.') + extension;
  const bool alreadyStored = QFileInfo::exists(destination);
  QSaveFile output(destination);
  if (!output.open(QIODevice::WriteOnly) || output.write(contents) != contents.size() || !output.commit())
    return false;
  const QModelIndex game = source.model->index(source.row, 0);
  QSqlQuery query(m_database);
  // kind is restricted by artworkOverrides above, never arbitrary SQL text.
  const QString column = kind + QStringLiteral("_path");
  query.prepare(QStringLiteral(
      "INSERT INTO artwork_overrides(source, runner, app_id, cover_path, hero_path, logo_path) "
      "VALUES(?, ?, ?, ?, ?, ?) ON CONFLICT(source, runner, app_id) DO UPDATE SET %1=excluded.%1").arg(column));
  query.addBindValue(game.data(GameRoles::Source).toString());
  query.addBindValue(runnerFor(game));
  query.addBindValue(game.data(GameRoles::AppId).toString());
  for (const QString& slot : {QStringLiteral("cover"), QStringLiteral("hero"), QStringLiteral("logo")})
    query.addBindValue(kind == slot ? destination : QStringLiteral(""));
  if (!query.exec()) {
    if (!alreadyStored) removeUnusedArtwork(destination);
    return false;
  }
  const QString previous = overrides->value(key);
  overrides->insert(key, destination);
  if (previous != destination) removeUnusedArtwork(previous);
  emit dataChanged(index(row), index(row), {GameRoles::CoverPath, GameRoles::CustomCover,
      GameRoles::HeroPath, GameRoles::CustomHero, GameRoles::LogoPath, GameRoles::CustomLogo});
  return true;
}

bool UnifiedGameModel::resetCustomArtwork(int row, const QString& kind) {
  auto* overrides = artworkOverrides(kind);
  const SourceRow source = mapRow(row);
  const QString key = gameKey(source);
  if (!overrides || source.model == nullptr || !m_database.isOpen() || !overrides->contains(key))
    return false;
  const QModelIndex game = source.model->index(source.row, 0);
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("UPDATE artwork_overrides SET %1_path='' "
      "WHERE source=? AND runner=? AND app_id=?").arg(kind));
  query.addBindValue(game.data(GameRoles::Source).toString());
  query.addBindValue(runnerFor(game));
  query.addBindValue(game.data(GameRoles::AppId).toString());
  if (!query.exec()) return false;
  removeUnusedArtwork(overrides->take(key));
  emit dataChanged(index(row), index(row), {GameRoles::CoverPath, GameRoles::CustomCover,
      GameRoles::HeroPath, GameRoles::CustomHero, GameRoles::LogoPath, GameRoles::CustomLogo});
  return true;
}

QVariantList UnifiedGameModel::installationIdentities(int row) const {
  QVariantList result;
  for (const SourceRow& member : groupRows(mapRow(row))) {
    const QModelIndex game = member.model->index(member.row, 0);
    result.append(QVariantMap{{QStringLiteral("source"), game.data(GameRoles::Source)},
                              {QStringLiteral("runner"), runnerFor(game)},
                              {QStringLiteral("appId"), game.data(GameRoles::AppId)},
                              {QStringLiteral("system"), game.data(GameRoles::System)},
                              {QStringLiteral("title"), game.data(GameRoles::Title)}});
  }
  return result;
}

bool UnifiedGameModel::installationAvailable(const QVariantMap& installation) const {
  const QString installPath = installation.value(QStringLiteral("installPath")).toString();
  if ((installation.contains(QStringLiteral("installed")) &&
       !installation.value(QStringLiteral("installed")).toBool()) ||
      (!installPath.isEmpty() && !GameLauncher::contentAvailable(installPath)))
    return false;
  if (GameLauncher::storesLaunchCommand(installation.value(QStringLiteral("source")).toString())) {
    QString executable, directory, error;
    QStringList arguments;
    if (!ManualGameModel::validateLaunch(installation.value(QStringLiteral("launchTarget")).toString(),
                                         installation.value(QStringLiteral("appId")).toString(),
                                         &executable, &arguments, &directory, &error))
      return false;
  }
  if (m_launchInspector) {
    const auto plan = m_launchInspector(installation);
    if (plan.value(QStringLiteral("supported")).toBool())
      return plan.value(QStringLiteral("available")).toBool();
  }
  return true;
}

bool UnifiedGameModel::hasLaunchableInstallation(int row) const {
  for (const SourceRow& member : groupRows(mapRow(row))) {
    const QModelIndex game = member.model->index(member.row, 0);
    // These are the inputs used by launch inspection. Artwork and display roles
    // are only needed when constructing an installation to show to the user.
    QVariantMap installation{{QStringLiteral("source"), game.data(GameRoles::Source)},
                             {QStringLiteral("runner"), game.data(GameRoles::Runner)},
                             {QStringLiteral("appId"), game.data(GameRoles::AppId)},
                             {QStringLiteral("system"), game.data(GameRoles::System)},
                             {QStringLiteral("flatpak"), game.data(GameRoles::Flatpak)},
                             {QStringLiteral("launchTarget"), game.data(GameRoles::LaunchTarget)},
                             {QStringLiteral("installPath"), game.data(GameRoles::InstallPath)}};
    const QVariant installed = game.data(GameRoles::Installed);
    if (installed.toBool() || member.model->roleNames().contains(GameRoles::Installed))
      installation.insert(QStringLiteral("installed"), installed);
    applyInstallationPathOverride(gameKey(member), installation);
    if (installationAvailable(installation))
      return true;
  }
  return false;
}

QVariantList UnifiedGameModel::installations(int row) const {
  QVariantList result;
  const SourceRow source = mapRow(row);
  const QString preferred = m_preferredForGroup.value(m_groupForGame.value(gameKey(source)));
  bool preferredAvailable = preferred.isEmpty();
  for (const SourceRow& member : groupRows(source)) {
    QVariantMap installation = gameMap(member);
    const bool isPreferred = !preferred.isEmpty() && gameKey(member) == preferred;
    installation.insert(QStringLiteral("preferred"), isPreferred);
    const bool available = installationAvailable(installation);
    installation.insert(QStringLiteral("launchAvailable"), available);
    if (isPreferred && available) {
      preferredAvailable = true;
    }
    result.append(installation);
  }
  for (QVariant& value : result) {
    QVariantMap installation = value.toMap();
    installation.insert(QStringLiteral("preferredUnavailable"), !preferredAvailable);
    value = installation;
  }
  return result;
}

int UnifiedGameModel::rowForGame(const QString& source, const QString& appId) const {
  if (source.isEmpty() || appId.isEmpty())
    return -1;
  return m_unifiedIndexForSourceApp.value(source + QChar::Null + appId, -1);
}

QVariantMap UnifiedGameModel::preferredInstallation(int row) const {
  const QVariantList entries = installations(row);
  for (const QVariant& entry : entries) {
    const QVariantMap game = entry.toMap();
    if (game.value(QStringLiteral("preferred")).toBool() &&
        game.value(QStringLiteral("launchAvailable")).toBool()) {
      return game;
    }
  }
  for (const QVariant& entry : entries) {
    if (entry.toMap().value(QStringLiteral("launchAvailable")).toBool()) {
      return entry.toMap();
    }
  }
  // Retain the usual repair action for installed entries before offering installation.
  for (const QVariant& entry : entries) {
    const QVariantMap game = entry.toMap();
    if (!game.contains(QStringLiteral("installed")) || game.value(QStringLiteral("installed")).toBool()) {
      return game;
    }
  }
  return entries.isEmpty() ? QVariantMap{} : entries.first().toMap();
}

bool UnifiedGameModel::setPreferredInstallation(int row, const QString& sourceName,
                                                const QString& runner, const QString& appId) {
  const SourceRow source = mapRow(row);
  const QString group = m_groupForGame.value(gameKey(source));
  if (group.isEmpty() || !m_database.isOpen()) {
    return false;
  }
  for (const SourceRow& member : groupRows(source)) {
    const QModelIndex game = member.model->index(member.row, 0);
    if (game.data(GameRoles::Source).toString() != sourceName || runnerFor(game) != runner ||
        game.data(GameRoles::AppId).toString() != appId) {
      continue;
    }
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO launch_preferences(group_id, source, runner, app_id) "
        "VALUES(?, ?, ?, ?)"));
    query.addBindValue(group);
    query.addBindValue(sourceName);
    query.addBindValue(runnerFor(game));
    query.addBindValue(appId);
    if (!query.exec()) {
      return false;
    }
    m_preferredForGroup.insert(group, gameKey(member));
    emit dataChanged(index(row), index(row));
    return true;
  }
  return false;
}

QVariantList UnifiedGameModel::linkCandidates(int row, const QString& search) const {
  QVariantList result;
  const SourceRow selected = mapRow(row);
  if (selected.model == nullptr) {
    return result;
  }
  QString query = search.trimmed();
  const QString selectedGroup = m_groupForGame.value(gameKey(selected));
  for (const SourceRow& candidate : m_rows) {
    const QString candidateKey = gameKey(candidate);
    if (candidateKey == gameKey(selected) ||
        (!selectedGroup.isEmpty() && m_groupForGame.value(candidateKey) == selectedGroup)) {
      continue;
    }
    const QModelIndex game = candidate.model->index(candidate.row, 0);
    if (!query.isEmpty() &&
        !game.data(GameRoles::Title).toString().contains(query, Qt::CaseInsensitive)) {
      continue;
    }
    result.append(gameMap(candidate));
    if (result.size() == 50) {
      break;
    }
  }
  return result;
}

bool UnifiedGameModel::linkOnce(const QString& source, const QString& runner,
                                const QString& appId, const QString& otherSource,
                                const QString& otherRunner, const QString& otherAppId) {
  if (!m_database.isOpen()) {
    return false;
  }
  const QString linkKey = QStringList{source, runner, appId, otherSource, otherRunner, otherAppId}
                              .join(QChar(u'\0'));
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("SELECT 1 FROM automatic_links WHERE link_key = ?"));
  query.addBindValue(linkKey);
  if (!query.exec() || query.next()) {
    return false;
  }
  const auto memberFor = [this](const QString& wantedSource, const QString& wantedRunner,
                                 const QString& wantedAppId) -> SourceRow {
    for (QAbstractItemModel* model : m_models) {
      for (int row = 0; row < model->rowCount(); ++row) {
        const SourceRow member{.model = model, .row = row};
        const QModelIndex game = model->index(row, 0);
        if (sourceEnabled(member) && game.data(GameRoles::Source).toString() == wantedSource &&
            runnerFor(game) == wantedRunner && game.data(GameRoles::AppId).toString() == wantedAppId) {
          return member;
        }
      }
    }
    return {};
  };
  const SourceRow selected = memberFor(source, runner, appId);
  const SourceRow other = memberFor(otherSource, otherRunner, otherAppId);
  if (selected.model == nullptr || other.model == nullptr) {
    return false;
  }
  const QString selectedKey = gameKey(selected);
  const QString otherKey = gameKey(other);
  if (selectedKey == otherKey) {
    return false;
  }
  const QString selectedGroup = m_groupForGame.value(selectedKey);
  const QString otherGroup = m_groupForGame.value(otherKey);
  // Remember a pair already linked by the player, without changing its preference.
  if (selectedGroup.isEmpty() || selectedGroup != otherGroup) {
    const int row = m_unifiedIndexForKey.value(selectedKey, -1);
    if (row < 0 || !linkGames(row, otherSource, otherRunner, otherAppId)) {
      return false;
    }
    if (selectedGroup.isEmpty() && otherGroup.isEmpty()) {
      const int linked = m_unifiedIndexForKey.value(selectedKey, -1);
      if (linked < 0 || !setPreferredInstallation(linked, source, runner, appId)) {
        return false;
      }
    }
  }
  query.prepare(QStringLiteral(
      "INSERT OR REPLACE INTO automatic_links(link_key, linked_at) VALUES(?, strftime('%s', 'now'))"));
  query.addBindValue(linkKey);
  return query.exec();
}

bool UnifiedGameModel::linkGames(int row, const QString& sourceName, const QString& runner,
                                 const QString& appId) {
  const SourceRow selected = mapRow(row);
  SourceRow target;
  for (QAbstractItemModel* model : m_models) {
    for (int sourceRow = 0; sourceRow < model->rowCount(); ++sourceRow) {
      const QModelIndex game = model->index(sourceRow, 0);
      if (game.data(GameRoles::Source).toString() == sourceName && runnerFor(game) == runner &&
          game.data(GameRoles::AppId).toString() == appId) {
        target = {.model = model, .row = sourceRow};
        break;
      }
    }
    if (target.model != nullptr) {
      break;
    }
  }
  const QString selectedKey = gameKey(selected);
  const QString targetKey = gameKey(target);
  if (selectedKey.isEmpty() || targetKey.isEmpty() || selectedKey == targetKey ||
      !m_database.isOpen() ||
      (!m_groupForGame.value(selectedKey).isEmpty() &&
       m_groupForGame.value(selectedKey) == m_groupForGame.value(targetKey))) {
    return false;
  }

  const QString selectedGroup = m_groupForGame.value(selectedKey);
  const QString targetGroup = m_groupForGame.value(targetKey);
  const QString groupId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  if (!m_database.transaction()) {
    return false;
  }
  QSqlQuery merge(m_database);
  merge.prepare(QStringLiteral(
      "UPDATE game_link_members SET group_id = ?, is_primary = 0 WHERE group_id = ?"));
  for (const QString& existingGroup : {selectedGroup, targetGroup}) {
    if (existingGroup.isEmpty()) {
      continue;
    }
    merge.bindValue(0, groupId);
    merge.bindValue(1, existingGroup);
    if (!merge.exec()) {
      m_database.rollback();
      return false;
    }
  }
  QSqlQuery insert(m_database);
  insert.prepare(QStringLiteral(
      "INSERT OR REPLACE INTO game_link_members(group_id, source, runner, app_id, is_primary) "
      "VALUES(?, ?, ?, ?, ?)"));
  for (const SourceRow& member : {selected, target}) {
    const QModelIndex game = member.model->index(member.row, 0);
    insert.bindValue(0, groupId);
    insert.bindValue(1, game.data(GameRoles::Source).toString());
    insert.bindValue(2, runnerFor(game));
    insert.bindValue(3, game.data(GameRoles::AppId).toString());
    insert.bindValue(4, gameKey(member) == selectedKey);
    if (!insert.exec()) {
      m_database.rollback();
      return false;
    }
  }
  QSqlQuery preference(m_database);
  preference.prepare(QStringLiteral(
      "INSERT INTO launch_preferences(group_id, source, runner, app_id) "
      "SELECT ?, source, runner, app_id FROM launch_preferences "
      "WHERE group_id IN (?, ?) ORDER BY CASE WHEN group_id = ? THEN 0 ELSE 1 END LIMIT 1"));
  preference.addBindValue(groupId);
  preference.addBindValue(selectedGroup);
  preference.addBindValue(targetGroup);
  preference.addBindValue(selectedGroup);
  if (!preference.exec()) {
    m_database.rollback();
    return false;
  }
  preference.prepare(QStringLiteral("DELETE FROM launch_preferences WHERE group_id IN (?, ?)"));
  preference.addBindValue(selectedGroup);
  preference.addBindValue(targetGroup);
  if (!preference.exec() || !m_database.commit()) {
    m_database.rollback();
    return false;
  }
  loadLinks();
  rebuildRows();
  return true;
}

bool UnifiedGameModel::unlinkGames(int row) {
  const SourceRow source = mapRow(row);
  const QString groupId = m_groupForGame.value(gameKey(source));
  if (groupId.isEmpty() || !m_database.isOpen()) {
    return false;
  }
  if (!m_database.transaction()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("DELETE FROM launch_preferences WHERE group_id = ?"));
  query.addBindValue(groupId);
  if (!query.exec()) {
    m_database.rollback();
    return false;
  }
  query.prepare(QStringLiteral("DELETE FROM game_link_members WHERE group_id = ?"));
  query.addBindValue(groupId);
  if (!query.exec() || !m_database.commit()) {
    m_database.rollback();
    return false;
  }
  loadLinks();
  rebuildRows();
  return true;
}

bool UnifiedGameModel::recordLaunch(int row, const QString& sourceName, const QString& runner,
                                    const QString& appId) {
  const SourceRow selected = mapRow(row);
  if (selected.model == nullptr || !m_database.isOpen()) {
    return false;
  }
  SourceRow launched;
  const QString normalizedRunner = runner.isNull() ? QStringLiteral("") : runner;
  for (const SourceRow& member : groupRows(selected)) {
    const QModelIndex game = member.model->index(member.row, 0);
    if (game.data(GameRoles::Source).toString() == sourceName &&
        runnerFor(game) == normalizedRunner && game.data(GameRoles::AppId).toString() == appId) {
      launched = member;
      break;
    }
  }
  const QString key = gameKey(launched);
  if (key.isEmpty()) {
    return false;
  }
  const qint64 launchedAt = QDateTime::currentSecsSinceEpoch();
  const qint64 previous = m_lastLaunchForGame.value(key);
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral(
      "INSERT INTO launch_activity(source, runner, app_id, last_launched, launch_count) "
      "VALUES(?, ?, ?, ?, 1) ON CONFLICT(source, runner, app_id) DO UPDATE SET last_launched = "
      "excluded.last_launched, launch_count = launch_count + 1"));
  query.addBindValue(sourceName);
  query.addBindValue(normalizedRunner);
  query.addBindValue(appId);
  query.addBindValue(launchedAt);
  if (!query.exec()) {
    return false;
  }
  m_lastLaunchForGame.insert(key, launchedAt);
  m_recordedLaunches.insert(sourceName + QLatin1Char('\n') + appId,
                            {sourceName, normalizedRunner, appId, previous, launchedAt});
  emit dataChanged(index(row), index(row), {GameRoles::Recent, GameRoles::LastPlayed});
  return true;
}

bool UnifiedGameModel::forgetLaunch(const QString& sourceName, const QString& appId) {
  const RecordedLaunch launch = m_recordedLaunches.take(sourceName + QLatin1Char('\n') + appId);
  const QString key = launch.source + QChar::Null + launch.runner + QChar::Null + launch.appId;
  if (launch.launchedAt == 0 || !m_database.isOpen() ||
      m_lastLaunchForGame.value(key) != launch.launchedAt)
    return false;
  QSqlQuery query(m_database);
  if (launch.previous > 0) {
    query.prepare(QStringLiteral(
        "UPDATE launch_activity SET last_launched = ?, launch_count = MAX(1, launch_count - 1) "
        "WHERE source = ? AND runner = ? AND app_id = ?"));
    query.addBindValue(launch.previous);
  } else {
    query.prepare(QStringLiteral(
        "DELETE FROM launch_activity WHERE source = ? AND runner = ? AND app_id = ?"));
  }
  query.addBindValue(launch.source);
  query.addBindValue(launch.runner);
  query.addBindValue(launch.appId);
  if (!query.exec()) return false;
  if (launch.previous > 0) m_lastLaunchForGame.insert(key, launch.previous);
  else m_lastLaunchForGame.remove(key);
  const int row = rowForGame(launch.source, launch.appId);
  if (row >= 0) emit dataChanged(index(row), index(row), {GameRoles::Recent, GameRoles::LastPlayed});
  return true;
}

bool UnifiedGameModel::setCompletionStatus(int row, const QString& status) {
  const SourceRow source = mapRow(row);
  const QString normalized = normalizedStatus(status);
  if (source.model == nullptr || !m_database.isOpen() ||
      (!status.trimmed().isEmpty() && normalized.isEmpty()) || !m_database.transaction()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral(
      "INSERT INTO game_organization(source, runner, app_id, completion_status, tags_json) "
      "VALUES(?, ?, ?, ?, '[]') ON CONFLICT(source, runner, app_id) DO UPDATE SET "
      "completion_status = excluded.completion_status"));
  const QVector<SourceRow> members = groupRows(source);
  for (const SourceRow& member : members) {
    const QModelIndex game = member.model->index(member.row, 0);
    query.bindValue(0, game.data(GameRoles::Source).toString());
    query.bindValue(1, runnerFor(game));
    query.bindValue(2, game.data(GameRoles::AppId).toString());
    query.bindValue(3, normalized);
    if (!query.exec()) {
      m_database.rollback();
      return false;
    }
  }
  if (!m_database.commit()) {
    return false;
  }
  for (const SourceRow& member : members) {
    m_organizationForGame[gameKey(member)].status = normalized;
  }
  emit dataChanged(index(row), index(row), {GameRoles::CompletionStatus});
  return true;
}

bool UnifiedGameModel::setPinned(int row, bool pinned) {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr || !m_database.isOpen() || !m_database.transaction()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral(
      "INSERT INTO game_organization(source, runner, app_id, completion_status, tags_json, pinned) "
      "VALUES(?, ?, ?, '', '[]', ?) ON CONFLICT(source, runner, app_id) DO UPDATE SET "
      "pinned = excluded.pinned"));
  const QVector<SourceRow> members = groupRows(source);
  for (const SourceRow& member : members) {
    const QModelIndex game = member.model->index(member.row, 0);
    query.bindValue(0, game.data(GameRoles::Source).toString());
    query.bindValue(1, runnerFor(game));
    query.bindValue(2, game.data(GameRoles::AppId).toString());
    query.bindValue(3, pinned ? 1 : 0);
    if (!query.exec()) {
      m_database.rollback();
      return false;
    }
  }
  if (!m_database.commit()) {
    return false;
  }
  for (const SourceRow& member : members) {
    m_organizationForGame[gameKey(member)].pinned = pinned;
  }
  emit dataChanged(index(row), index(row), {GameRoles::Pinned});
  return true;
}

bool UnifiedGameModel::setTags(int row, const QString& tags) {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr || !m_database.isOpen()) {
    return false;
  }
  const QStringList normalized = normalizedTags(tags);
  QJsonArray jsonTags;
  for (const QString& tag : normalized) {
    jsonTags.append(tag);
  }
  const QString json = QString::fromUtf8(QJsonDocument(jsonTags).toJson(QJsonDocument::Compact));
  if (!m_database.transaction()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral(
      "INSERT INTO game_organization(source, runner, app_id, completion_status, tags_json) "
      "VALUES(?, ?, ?, '', ?) ON CONFLICT(source, runner, app_id) DO UPDATE SET tags_json = "
      "excluded.tags_json"));
  const QVector<SourceRow> members = groupRows(source);
  for (const SourceRow& member : members) {
    const QModelIndex game = member.model->index(member.row, 0);
    query.bindValue(0, game.data(GameRoles::Source).toString());
    query.bindValue(1, runnerFor(game));
    query.bindValue(2, game.data(GameRoles::AppId).toString());
    query.bindValue(3, json);
    if (!query.exec()) {
      m_database.rollback();
      return false;
    }
  }
  if (!m_database.commit()) {
    return false;
  }
  for (const SourceRow& member : members) {
    m_organizationForGame[gameKey(member)].tags = normalized;
  }
  emit dataChanged(index(row), index(row), {GameRoles::Tags});
  emit collectionsChanged();
  return true;
}

QString UnifiedGameModel::gameNote(int row) const {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr) return {};
  for (const SourceRow& member : groupRows(source)) {
    const QString note = m_notesForGame.value(gameKey(member));
    if (!note.isEmpty()) return note;
  }
  return {};
}

bool UnifiedGameModel::setGameNote(int row, const QString& rawNote) {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr || !m_database.isOpen()) return false;
  QString normalized = rawNote;
  normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
  normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
  if (normalized.size() > PersonalDataRules::kMaxGameNoteLength ||
      PersonalDataRules::hasDisallowedNoteControlCharacters(normalized)) {
    return false;
  }
  const QString stored = normalized.trimmed().isEmpty() ? QString{} : normalized;
  if (!m_database.transaction()) return false;
  QSqlQuery query(m_database);
  const QVector<SourceRow> members = groupRows(source);
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  for (const SourceRow& member : members) {
    const QModelIndex game = member.model->index(member.row, 0);
    if (stored.isEmpty()) {
      query.prepare(QStringLiteral(
          "DELETE FROM game_notes WHERE source = ? AND runner = ? AND app_id = ?"));
      query.addBindValue(game.data(GameRoles::Source).toString());
      query.addBindValue(runnerFor(game));
      query.addBindValue(game.data(GameRoles::AppId).toString());
    } else {
      query.prepare(QStringLiteral(
          "INSERT INTO game_notes(source, runner, app_id, note, updated_at) VALUES(?, ?, ?, ?, ?) "
          "ON CONFLICT(source, runner, app_id) DO UPDATE SET note = excluded.note, "
          "updated_at = excluded.updated_at"));
      query.addBindValue(game.data(GameRoles::Source).toString());
      query.addBindValue(runnerFor(game));
      query.addBindValue(game.data(GameRoles::AppId).toString());
      query.addBindValue(stored);
      query.addBindValue(now);
    }
    if (!query.exec()) {
      m_database.rollback();
      return false;
    }
  }
  if (!m_database.commit()) return false;
  for (const SourceRow& member : members) {
    const QString key = gameKey(member);
    if (stored.isEmpty()) {
      m_notesForGame.remove(key);
    } else {
      m_notesForGame.insert(key, stored);
    }
  }
  emit dataChanged(index(row), index(row), {GameRoles::Note});
  return true;
}

void UnifiedGameModel::reloadNotes() {
  if (!m_database.isOpen()) return;
  loadNotes();
  if (rowCount() > 0) {
    emit dataChanged(index(0), index(rowCount() - 1), {GameRoles::Note});
  }
}

void UnifiedGameModel::requestDiskUsage(int row) {
  const SourceRow source = mapRow(row);
  if (source.model == nullptr) return;
  QVector<DiskUsageScanner::Request> requests;
  for (const SourceRow& member : groupRows(source)) {
    const QModelIndex game = member.model->index(member.row, 0);
    if (game.data(GameRoles::IsPortal).toBool()) continue;
    const QString key = gameKey(member);
    const QString overridePath = m_launchSetups.value(key).value(QStringLiteral("path")).toString();
    const QString installPath =
        !overridePath.isEmpty() ? overridePath : game.data(GameRoles::InstallPath).toString();
    requests.append({key, game.data(GameRoles::Source).toString(),
                     game.data(GameRoles::AppId).toString(), installPath,
                     game.data(GameRoles::LaunchTarget).toString()});
  }
  if (!requests.isEmpty()) m_diskUsage.request(requests);
}

void UnifiedGameModel::requestAllDiskUsage() {
  QVector<DiskUsageScanner::Request> requests;
  requests.reserve(m_rows.size());
  for (const SourceRow& row : m_rows) {
    if (!row.model) continue;
    const QModelIndex game = row.model->index(row.row, 0);
    if (game.data(GameRoles::IsPortal).toBool()) continue;
    const QVariant installed = game.data(GameRoles::Installed);
    if (installed.isValid() && !installed.toBool()) continue;
    const QString key = gameKey(row);
    const QString overridePath = m_launchSetups.value(key).value(QStringLiteral("path")).toString();
    const QString installPath =
        !overridePath.isEmpty() ? overridePath : game.data(GameRoles::InstallPath).toString();
    if (installPath.isEmpty() && game.data(GameRoles::LaunchTarget).toString().isEmpty()) continue;
    requests.append({key, game.data(GameRoles::Source).toString(),
                     game.data(GameRoles::AppId).toString(), installPath,
                     game.data(GameRoles::LaunchTarget).toString()});
  }
  if (!requests.isEmpty()) m_diskUsage.request(requests);
}

bool UnifiedGameModel::openInstallFolder(const QString& path) const {
  return m_diskUsage.openInstallFolder(path);
}

bool UnifiedGameModel::createCollection(const QString& name) {
  const QString normalized = normalizedCollectionName(name);
  if (normalized.isEmpty() || !m_database.isOpen()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("INSERT INTO collections(name, created_at) VALUES(?, ?)"));
  query.addBindValue(normalized);
  query.addBindValue(QDateTime::currentSecsSinceEpoch());
  if (!query.exec()) {
    return false;
  }
  loadCollections();
  emit collectionsChanged();
  return true;
}

bool UnifiedGameModel::deleteCollection(const QString& name) {
  QString storedName;
  for (const QString& collection : m_collectionNames) {
    if (collection.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
      storedName = collection;
      break;
    }
  }
  if (storedName.isEmpty() || !m_database.isOpen() || !m_database.transaction()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(QStringLiteral("DELETE FROM collection_games WHERE collection_name = ?"));
  query.addBindValue(storedName);
  bool okay = query.exec();
  query.prepare(QStringLiteral("DELETE FROM collections WHERE name = ?"));
  query.addBindValue(storedName);
  okay = okay && query.exec();
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    return false;
  }
  loadCollections();
  if (!m_rows.isEmpty()) {
    emit dataChanged(index(0), index(m_rows.size() - 1), {GameRoles::Collections});
  }
  emit collectionsChanged();
  return true;
}

bool UnifiedGameModel::setCollectionMembership(int row, const QString& name, bool included) {
  const SourceRow source = mapRow(row);
  QString storedName;
  for (const QString& collection : m_collectionNames) {
    if (collection.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
      storedName = collection;
      break;
    }
  }
  if (source.model == nullptr || storedName.isEmpty() || !m_database.isOpen() ||
      !m_database.transaction()) {
    return false;
  }
  QSqlQuery query(m_database);
  query.prepare(included
                    ? QStringLiteral("INSERT OR IGNORE INTO collection_games(collection_name, "
                                     "source, runner, app_id) VALUES(?, ?, ?, ?)")
                    : QStringLiteral("DELETE FROM collection_games WHERE collection_name = ? AND "
                                     "source = ? AND runner = ? AND app_id = ?"));
  const QVector<SourceRow> members = groupRows(source);
  for (const SourceRow& member : members) {
    const QModelIndex game = member.model->index(member.row, 0);
    query.bindValue(0, storedName);
    query.bindValue(1, game.data(GameRoles::Source).toString());
    query.bindValue(2, runnerFor(game));
    query.bindValue(3, game.data(GameRoles::AppId).toString());
    if (!query.exec()) {
      m_database.rollback();
      return false;
    }
  }
  if (!m_database.commit()) {
    m_database.rollback();
    return false;
  }
  for (const SourceRow& member : members)
    updateCollectionMembership(gameKey(member), storedName, included);
  emit dataChanged(index(row), index(row), {GameRoles::Collections});
  return true;
}

void UnifiedGameModel::updateCollectionMembership(const QString& key, const QString& collection,
                                                  bool included) {
  if (included) {
    auto& memberships = m_collectionsForGame[key];
    if (!memberships.contains(collection)) {
      memberships.append(collection);
      memberships.sort(Qt::CaseInsensitive);
    }
  } else {
    const auto found = m_collectionsForGame.find(key);
    if (found == m_collectionsForGame.end())
      return;
    found->removeAll(collection);
    if (found->isEmpty())
      m_collectionsForGame.erase(found);
  }
}

QStringList UnifiedGameModel::collectionNames() const { return m_collectionNames; }

QStringList UnifiedGameModel::tagNames() const {
  QStringList result;
  for (const OrganizationState& state : m_organizationForGame) {
    for (const QString& tag : state.tags) {
      if (std::none_of(result.cbegin(), result.cend(), [&tag](const QString& item) {
            return item.compare(tag, Qt::CaseInsensitive) == 0;
          })) {
        result.append(tag);
      }
    }
  }
  result.sort(Qt::CaseInsensitive);
  return result;
}

UnifiedGameModel::SourceRow UnifiedGameModel::mapRow(int row) const {
  if (row < 0 || row >= m_rows.size()) {
    return {};
  }
  return m_rows.at(row);
}

QString UnifiedGameModel::gameKey(const SourceRow& source) const {
  if (source.model == nullptr) {
    return {};
  }
  const QModelIndex game = source.model->index(source.row, 0);
  const QString gameSource = game.data(GameRoles::Source).toString();
  const QString appId = game.data(GameRoles::AppId).toString();
  if (gameSource.isEmpty() || appId.isEmpty()) {
    return {};
  }
  return gameSource + QChar::Null + runnerFor(game) + QChar::Null + appId;
}

UnifiedGameModel::SourceRow UnifiedGameModel::sourceForKey(const QString& key) const {
  return m_rowForKey.value(key);
}

bool UnifiedGameModel::sourceEnabled(const SourceRow& source) const {
  if (source.model == nullptr) {
    return false;
  }
  return !m_disabledSources.contains(
      source.model->index(source.row, 0).data(GameRoles::Source).toString());
}

QVector<UnifiedGameModel::SourceRow> UnifiedGameModel::groupRows(const SourceRow& source) const {
  QVector<SourceRow> rows;
  if (source.model == nullptr) {
    return rows;
  }
  rows.append(source);
  const QString key = gameKey(source);
  const QString groupId = m_groupForGame.value(key);
  if (groupId.isEmpty()) {
    return rows;
  }
  for (const SourceRow& candidate : m_rowsForGroup.value(groupId)) {
    if (candidate.model != source.model || candidate.row != source.row) {
      rows.append(candidate);
    }
  }
  return rows;
}

QVariantMap UnifiedGameModel::gameMap(const SourceRow& source) const {
  QVariantMap result;
  if (source.model == nullptr) {
    return result;
  }
  const QModelIndex game = source.model->index(source.row, 0);
  const auto roles = source.model->roleNames();
  for (auto iterator = roles.cbegin(); iterator != roles.cend(); ++iterator) {
    result.insert(QString::fromUtf8(iterator.value()), game.data(iterator.key()));
  }
  const auto flags = m_userFlags.value(gameKey(source));
  for (auto flag = flags.cbegin(); flag != flags.cend(); ++flag) result.insert(flag.key(), flag.value());
  const QString override = m_coverOverrides.value(gameKey(source));
  if (QFileInfo::exists(override)) {
    result.insert(QStringLiteral("coverPath"), GameModelUtils::localFileUrl(override));
    result.insert(QStringLiteral("customCover"), true);
  } else {
    result.insert(QStringLiteral("customCover"), false);
  }
  const QString hero = m_heroOverrides.value(gameKey(source));
  const QString logo = m_logoOverrides.value(gameKey(source));
  result.insert(QStringLiteral("customHero"), QFileInfo::exists(hero));
  result.insert(QStringLiteral("customLogo"), QFileInfo::exists(logo));
  if (QFileInfo::exists(hero)) result.insert(QStringLiteral("heroPath"), GameModelUtils::localFileUrl(hero));
  if (QFileInfo::exists(logo)) result.insert(QStringLiteral("logoPath"), GameModelUtils::localFileUrl(logo));
  const qint64 lastPlayed = std::max(game.data(GameRoles::LastPlayed).toLongLong(),
                                     m_lastLaunchForGame.value(gameKey(source)));
  result.insert(QStringLiteral("lastPlayed"), lastPlayed);
  result.insert(QStringLiteral("recent"), lastPlayed > 0);
  result.insert(QStringLiteral("completionStatus"),
                m_organizationForGame.value(gameKey(source)).status);
  result.insert(QStringLiteral("tags"), m_organizationForGame.value(gameKey(source)).tags);
  result.insert(QStringLiteral("collections"), m_collectionsForGame.value(gameKey(source)));
  applyInstallationPathOverride(gameKey(source), result);
  return result;
}

void UnifiedGameModel::applyInstallationPathOverride(const QString& key,
                                                     QVariantMap& installation) const {
  const QString repaired = m_launchSetups.value(key).value(QStringLiteral("path")).toString();
  if (repaired.isEmpty())
    return;
  installation.insert(QStringLiteral("installPath"), repaired);
  const auto availability = m_reviewAvailability.constFind(key);
  installation.insert(QStringLiteral("installed"),
                      availability == m_reviewAvailability.cend() || !availability->pathChecked ||
                          availability->contentAvailable);
}

void UnifiedGameModel::beginBatchUpdate() {
  ++m_batchDepth;
}

void UnifiedGameModel::endBatchUpdate() {
  Q_ASSERT(m_batchDepth > 0);
  if (--m_batchDepth == 0 && m_rebuildPending) {
    m_rebuildPending = false;
    rebuildRows();
  }
}

void UnifiedGameModel::rebuildRows() {
  if (m_batchDepth > 0) {
    m_rebuildPending = true;
    return;
  }
  // Nine sources scan on startup and each one signals as it loads, so this runs many times in
  // the first seconds. A full reset destroys and recreates every card, which is what made the
  // grid blink through startup, so compose the library first and then emit the smallest change
  // that describes it: nothing at all when the result is identical, an insert when games were
  // only added, and a reset only when games genuinely moved or disappeared.
  QVector<SourceRow> rows;
  QHash<QString, SourceRow> rowForKey;
  QHash<QString, QVector<SourceRow>> rowsForGroup;
  QHash<QString, QStringList> groupMemberKeys;
  QHash<const QAbstractItemModel*, QSet<QString>> sourcesForModel;
  for (QAbstractItemModel* model : m_models) {
    QSet<QString>& sources = sourcesForModel[model];
    for (int row = 0; row < model->rowCount(); ++row) {
      const SourceRow source{.model = model, .row = row};
      const QString sourceName = model->index(row, 0).data(GameRoles::Source).toString();
      if (!sourceName.isEmpty())
        sources.insert(sourceName);
      if (m_disabledSources.contains(sourceName)) {
        continue;
      }
      const QString key = gameKey(source);
      if (key.isEmpty()) {
        continue;
      }
      rowForKey.insert(key, source);
      const QString groupId = m_groupForGame.value(key);
      if (!groupId.isEmpty()) {
        rowsForGroup[groupId].append(source);
        groupMemberKeys[groupId].append(key);
      }
    }
  }
  QSet<QString> addedGroups;
  for (QAbstractItemModel* model : m_models) {
    for (int row = 0; row < model->rowCount(); ++row) {
      const SourceRow source{.model = model, .row = row};
      if (!sourceEnabled(source)) {
        continue;
      }
      const QString groupId = m_groupForGame.value(gameKey(source));
      if (groupId.isEmpty()) {
        rows.append(source);
      } else if (!addedGroups.contains(groupId)) {
        SourceRow representative = rowForKey.value(m_primaryForGroup.value(groupId));
        rows.append(representative.model == nullptr ? source : representative);
        addedGroups.insert(groupId);
      }
    }
  }

  QStringList keys;
  QHash<QString, int> unifiedIndexForKey;
  QHash<QString, int> unifiedIndexForGroup;
  QHash<QString, int> unifiedIndexForSourceApp;
  QHash<const QAbstractItemModel*, QVector<int>> unifiedRowsForSource;
  for (QAbstractItemModel* model : m_models)
    unifiedRowsForSource.insert(model, QVector<int>(model->rowCount(), -1));
  // A game key is source, runner and app id; the guide only knows the source and app id.
  const auto indexSourceApp = [&unifiedIndexForSourceApp](const QString& key, int row) {
    if (key.isEmpty())
      return;
    const QString sourceApp =
        key.left(key.indexOf(QChar::Null) + 1) + key.mid(key.lastIndexOf(QChar::Null) + 1);
    if (!unifiedIndexForSourceApp.contains(sourceApp))
      unifiedIndexForSourceApp.insert(sourceApp, row);
  };
  keys.reserve(rows.size());
  for (int row = 0; row < rows.size(); ++row) {
    const SourceRow& source = rows.at(row);
    QVector<int>& sourceRows = unifiedRowsForSource[source.model];
    if (source.row >= 0 && source.row < sourceRows.size())
      sourceRows[source.row] = row;
    const QString key = gameKey(source);
    keys.append(key);
    const QString groupId = m_groupForGame.value(key);
    if (groupId.isEmpty()) {
      unifiedIndexForKey.insert(key, row);
      indexSourceApp(key, row);
    } else {
      unifiedIndexForGroup.insert(groupId, row);
      for (const SourceRow& member : rowsForGroup.value(groupId)) {
        const QString memberKey = gameKey(member);
        unifiedIndexForKey.insert(memberKey, row);
        indexSourceApp(memberKey, row);
      }
    }
  }
  const auto adopt = [&] {
    m_rows = rows;
    m_rowKeys = keys;
    m_rowForKey = rowForKey;
    m_rowsForGroup = rowsForGroup;
    m_groupMemberKeys = groupMemberKeys;
    m_unifiedIndexForKey = unifiedIndexForKey;
    m_unifiedIndexForGroup = unifiedIndexForGroup;
    m_unifiedIndexForSourceApp = unifiedIndexForSourceApp;
    m_unifiedRowsForSource = unifiedRowsForSource;
    m_sourcesForModel = sourcesForModel;
  };
  if (keys == m_rowKeys) {
    // A rescan that found the same games. The row mapping may point at different source rows,
    // so take it, but say nothing: the view is already correct and any real change to a game
    // arrives through dataChanged.
    const bool membersChanged = groupMemberKeys != m_groupMemberKeys;
    adopt();
    // Turning off a source whose games are all linked keeps every row but changes their sources.
    if (membersChanged && !m_rows.isEmpty())
      emit dataChanged(index(0), index(m_rows.size() - 1), {GameRoles::LinkedSources, GameRoles::Linked});
    refreshSourceErrors();
    scheduleReviewAvailability(true);
    return;
  }
  if (keys.size() > m_rowKeys.size() &&
      QStringList(keys.mid(0, m_rowKeys.size())) == m_rowKeys) {
    // A source finished scanning and added games. Appending keeps every card already on screen,
    // along with its artwork and the selection.
    beginInsertRows(QModelIndex(), m_rowKeys.size(), keys.size() - 1);
    adopt();
    endInsertRows();
    refreshSourceErrors();
    scheduleReviewAvailability(true);
    return;
  }
  beginResetModel();
  adopt();
  endResetModel();
  refreshSourceErrors();
  scheduleReviewAvailability(true);
}

void UnifiedGameModel::loadUserFlags() {
  m_userFlags.clear();
  QSqlQuery query(m_database);
  if (!query.exec("SELECT source, runner, app_id, favorite, hidden FROM user_game_flags")) return;
  while (query.next()) {
    QVariantMap flags;
    if (!query.value(3).isNull()) flags.insert("favorite", query.value(3).toBool());
    if (!query.value(4).isNull()) flags.insert("hidden", query.value(4).toBool());
    m_userFlags.insert(query.value(0).toString() + QChar::Null + query.value(1).toString()
        + QChar::Null + query.value(2).toString(), flags);
  }
}

bool UnifiedGameModel::bulkOrganize(const QStringList& identities, const QVariantMap& changes) {
  static const QSet<QString> allowed{"favorite", "hidden", "status", "tagsAdd", "tagsRemove", "collection", "collectionIncluded"};
  if (!m_database.isOpen() || identities.isEmpty() || changes.isEmpty()) return false;
  for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
    if (!allowed.contains(it.key())) return false;
    const bool boolean = it.key() == "favorite" || it.key() == "hidden" || it.key() == "collectionIncluded";
    if (it.value().metaType().id() != (boolean ? QMetaType::Bool : QMetaType::QString)) return false;
    if (!boolean && (it.value().toString().size() > 4096 || it.value().toString().contains(QChar::Null))) return false;
  }
  const QString status = normalizedStatus(changes.value("status").toString());
  if (changes.contains("status") && !changes.value("status").toString().trimmed().isEmpty() && status.isEmpty()) return false;
  QString collection;
  if (changes.contains("collection") != changes.contains("collectionIncluded")) return false;
  if (changes.contains("collection")) {
    collection = normalizedCollectionName(changes.value("collection").toString());
    if (collection.isEmpty()) return false;
    for (const auto& existing : m_collectionNames) {
      if (existing.compare(collection, Qt::CaseInsensitive) == 0) { collection = existing; break; }
    }
    if (!changes.value("collectionIncluded").toBool() && !m_collectionNames.contains(collection)) return false;
  }
  for (const QString& field : {QStringLiteral("tagsAdd"), QStringLiteral("tagsRemove")}) {
    QStringList unique;
    for (const auto& raw : changes.value(field).toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
      const QString tag = raw.trimmed().simplified();
      if (tag.size() > 32) return false;
      if (PersonalDataRules::hasControlCharacters(raw)) return false;
      if (!tag.isEmpty() && !unique.contains(tag, Qt::CaseInsensitive)) unique.append(tag);
    }
    if (unique.size() > 20) return false;
  }
  const QStringList addTags = normalizedTags(changes.value("tagsAdd").toString());
  const QStringList removeTags = normalizedTags(changes.value("tagsRemove").toString());
  if ((changes.contains("tagsAdd") && addTags.isEmpty()) ||
      (changes.contains("tagsRemove") && removeTags.isEmpty())) return false;
  QHash<QString, SourceRow> members;
  for (const auto& key : identities) {
    const auto source = sourceForKey(key);
    if (!source.model || !sourceEnabled(source)) return false;
    for (const auto& member : groupRows(source)) members.insert(gameKey(member), member);
  }
  if (members.isEmpty() || !m_database.transaction()) return false;
  const auto fail = [this] { m_database.rollback(); return false; };
  QSqlQuery query(m_database);
  if (!collection.isEmpty() && changes.value("collectionIncluded").toBool()) {
    query.prepare("INSERT OR IGNORE INTO collections(name, created_at) VALUES(?, ?)");
    query.addBindValue(collection); query.addBindValue(QDateTime::currentSecsSinceEpoch());
    if (!query.exec()) return fail();
  }
  // All writes use this connection. Source scanners and their launcher data are not modified.
  for (auto member = members.cbegin(); member != members.cend(); ++member) {
    const auto game = member.value().model->index(member.value().row, 0);
    const QString source = game.data(GameRoles::Source).toString();
    const QString runner = runnerFor(game);
    const QString appId = game.data(GameRoles::AppId).toString();
    for (const QString& flag : {QStringLiteral("favorite"), QStringLiteral("hidden")}) {
      if (!changes.contains(flag)) continue;
      query.prepare(QStringLiteral("INSERT INTO user_game_flags(source, runner, app_id, %1) VALUES(?, ?, ?, ?) "
          "ON CONFLICT(source, runner, app_id) DO UPDATE SET %1=excluded.%1").arg(flag));
      query.addBindValue(source); query.addBindValue(runner); query.addBindValue(appId); query.addBindValue(changes.value(flag).toBool());
      if (!query.exec()) return fail();
    }
    if (changes.contains("status") || changes.contains("tagsAdd") || changes.contains("tagsRemove")) {
      auto organization = m_organizationForGame.value(member.key());
      if (changes.contains("status")) organization.status = status;
      for (const auto& tag : removeTags) organization.tags.removeIf([&tag](const QString& value) { return value.compare(tag, Qt::CaseInsensitive) == 0; });
      for (const auto& tag : addTags) if (!organization.tags.contains(tag, Qt::CaseInsensitive)) organization.tags.append(tag);
      if (organization.tags.size() > 20) return fail();
      QJsonArray tags;
      for (const auto& tag : organization.tags) tags.append(tag);
      query.prepare("INSERT INTO game_organization(source, runner, app_id, completion_status, tags_json) VALUES(?, ?, ?, ?, ?) "
          "ON CONFLICT(source, runner, app_id) DO UPDATE SET completion_status=excluded.completion_status, tags_json=excluded.tags_json");
      query.addBindValue(source); query.addBindValue(runner); query.addBindValue(appId); query.addBindValue(organization.status.isNull() ? QStringLiteral("") : organization.status);
      query.addBindValue(QString::fromUtf8(QJsonDocument(tags).toJson(QJsonDocument::Compact)));
      if (!query.exec()) return fail();
    }
    if (!collection.isEmpty()) {
      query.prepare(changes.value("collectionIncluded").toBool()
          ? "INSERT OR IGNORE INTO collection_games(collection_name, source, runner, app_id) VALUES(?, ?, ?, ?)"
          : "DELETE FROM collection_games WHERE collection_name=? AND source=? AND runner=? AND app_id=?");
      query.addBindValue(collection); query.addBindValue(source); query.addBindValue(runner); query.addBindValue(appId);
      if (!query.exec()) return fail();
    }
  }
  if (!m_database.commit()) return fail();
  loadUserFlags();
  loadOrganization();
  if (!collection.isEmpty()) {
    if (!m_collectionNames.contains(collection))
      loadCollections();
    else
      for (auto member = members.cbegin(); member != members.cend(); ++member)
        updateCollectionMembership(member.key(), collection,
                                   changes.value("collectionIncluded").toBool());
  }
  if (!m_rows.isEmpty()) emit dataChanged(index(0), index(m_rows.size() - 1),
      {GameRoles::Favorite, GameRoles::Hidden, GameRoles::CompletionStatus, GameRoles::Tags, GameRoles::Collections});
  emit collectionsChanged();
  return true;
}

QVariantList UnifiedGameModel::savedFilters() const {
  QVariantList result;
  if (!m_database.isOpen()) return result;
  QSqlQuery query(m_database);
  if (!query.exec("SELECT id, name, state_json FROM saved_filters ORDER BY name_key")) return result;
  while (query.next()) {
    result.append(QVariantMap{{"id", query.value(0)}, {"name", query.value(1)},
        {"state", QJsonDocument::fromJson(query.value(2).toByteArray()).object().toVariantMap()}});
  }
  return result;
}

bool UnifiedGameModel::saveFilter(const QString& id, const QString& name, const QVariantMap& state) {
  if (!m_database.isOpen() || id.isEmpty() || name.isEmpty()) return false;
  const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(state)).toJson(QJsonDocument::Compact);
  if (json.size() > 32768) return false;
  QSqlQuery query(m_database);
  query.prepare("INSERT INTO saved_filters(id, name, name_key, state_json) VALUES(?, ?, ?, ?) "
                "ON CONFLICT(id) DO UPDATE SET name=excluded.name, name_key=excluded.name_key, state_json=excluded.state_json");
  query.addBindValue(id);
  query.addBindValue(name);
  query.addBindValue(name.normalized(QString::NormalizationForm_C).toCaseFolded());
  query.addBindValue(json);
  if (!query.exec()) return false;
  emit savedFiltersChanged();
  return true;
}

bool UnifiedGameModel::removeFilter(const QString& id) {
  if (!m_database.isOpen()) return false;
  QSqlQuery query(m_database);
  query.prepare("DELETE FROM saved_filters WHERE id=?");
  query.addBindValue(id);
  if (!query.exec() || query.numRowsAffected() != 1) return false;
  emit savedFiltersChanged();
  return true;
}

bool UnifiedGameModel::openArtworkDatabase(const QString& path) {
  m_databasePath = path;
  m_artworkRoot = QFileInfo(path).absolutePath() + QStringLiteral("/artwork");
  m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
  m_database.setDatabaseName(path);
  if (!openTunedDatabase(m_database)) {
    return false;
  }
  QSqlQuery query(m_database);
  if (!query.exec("CREATE TABLE IF NOT EXISTS user_game_flags (source TEXT NOT NULL, runner TEXT NOT NULL, "
                  "app_id TEXT NOT NULL, favorite INTEGER, hidden INTEGER, PRIMARY KEY(source, runner, app_id))")) return false;
  if (!query.exec("CREATE TABLE IF NOT EXISTS saved_filters (id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                  "name_key TEXT NOT NULL UNIQUE, state_json TEXT NOT NULL)")) return false;
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS artwork_overrides (source TEXT NOT NULL, runner TEXT NOT "
          "NULL, app_id TEXT NOT NULL, cover_path TEXT NOT NULL, PRIMARY KEY(source, runner, "
          "app_id))"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS game_link_members (group_id TEXT NOT NULL, source TEXT NOT "
          "NULL, runner TEXT NOT NULL, app_id TEXT NOT NULL, is_primary INTEGER NOT NULL DEFAULT "
          "0, PRIMARY KEY(source, runner, app_id))"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS launch_activity (source TEXT NOT NULL, runner TEXT NOT "
          "NULL, app_id TEXT NOT NULL, last_launched INTEGER NOT NULL, launch_count INTEGER NOT "
          "NULL DEFAULT 1, PRIMARY KEY(source, runner, app_id))"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS game_organization (source TEXT NOT NULL, runner TEXT NOT "
          "NULL, app_id TEXT NOT NULL, completion_status TEXT NOT NULL DEFAULT '', tags_json TEXT "
          "NOT NULL DEFAULT '[]', pinned INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(source, runner, app_id))"))) {
    return false;
  }
  // Libraries created before pinning existed get the column added in place.
  {
    QSqlQuery columns(m_database);
    bool hasPinned = false;
    if (columns.exec(QStringLiteral("PRAGMA table_info(game_organization)"))) {
      while (columns.next()) {
        hasPinned = hasPinned || columns.value(1).toString() == QLatin1String("pinned");
      }
    }
    if (!hasPinned) {
      query.exec(QStringLiteral("ALTER TABLE game_organization ADD COLUMN pinned INTEGER NOT NULL DEFAULT 0"));
    }
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS collections (name TEXT PRIMARY KEY COLLATE NOCASE, "
          "created_at INTEGER NOT NULL)"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS collection_games (collection_name TEXT NOT NULL, source "
          "TEXT NOT NULL, runner TEXT NOT NULL, app_id TEXT NOT NULL, PRIMARY KEY(collection_name, "
          "source, runner, app_id))"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS launch_preferences (group_id TEXT PRIMARY KEY, "
          "source TEXT NOT NULL, runner TEXT NOT NULL, app_id TEXT NOT NULL)"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS automatic_links (link_key TEXT PRIMARY KEY, "
          "linked_at INTEGER NOT NULL)"))) {
    return false;
  }
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS game_notes (source TEXT NOT NULL, runner TEXT NOT NULL, "
          "app_id TEXT NOT NULL, note TEXT NOT NULL DEFAULT '', updated_at INTEGER NOT NULL "
          "DEFAULT 0, PRIMARY KEY(source, runner, app_id))"))) {
    return false;
  }
  QSet<QString> artworkColumns;
  if (!query.exec(QStringLiteral("PRAGMA table_info(artwork_overrides)"))) return false;
  while (query.next()) artworkColumns.insert(query.value(1).toString());
  for (const QString& column : {QStringLiteral("hero_path"), QStringLiteral("logo_path")}) {
    if (!artworkColumns.contains(column) && !query.exec(QStringLiteral(
        "ALTER TABLE artwork_overrides ADD COLUMN %1 TEXT NOT NULL DEFAULT ''").arg(column))) return false;
  }
  // SteamGameModel owns PRAGMA user_version for the shared database. The organization tables
  // above are created idempotently, so nothing here depends on a version stamp.
  loadArtworkOverrides();
  loadLinks();
  loadLaunchActivity();
  loadOrganization();
  loadNotes();
  loadUserFlags();
  loadCollections();
  return true;
}

void UnifiedGameModel::loadArtworkOverrides() {
  QSqlQuery query(m_database);
  if (!query.exec(
          QStringLiteral("SELECT source, runner, app_id, cover_path, hero_path, logo_path FROM artwork_overrides"))) {
    return;
  }
  while (query.next()) {
    const QString key = query.value(0).toString() + QChar::Null + query.value(1).toString() +
                        QChar::Null + query.value(2).toString();
    if (!query.value(3).toString().isEmpty()) m_coverOverrides.insert(key, query.value(3).toString());
    if (!query.value(4).toString().isEmpty()) m_heroOverrides.insert(key, query.value(4).toString());
    if (!query.value(5).toString().isEmpty()) m_logoOverrides.insert(key, query.value(5).toString());
  }
}

void UnifiedGameModel::loadLinks() {
  m_groupForGame.clear();
  m_primaryForGroup.clear();
  m_preferredForGroup.clear();
  QSqlQuery query(m_database);
  if (query.exec(
          QStringLiteral("SELECT group_id, source, runner, app_id FROM launch_preferences"))) {
    while (query.next()) {
      m_preferredForGroup.insert(query.value(0).toString(),
                                 query.value(1).toString() + QChar::Null +
                                     query.value(2).toString() + QChar::Null +
                                     query.value(3).toString());
    }
  }
  if (!query.exec(QStringLiteral(
          "SELECT group_id, source, runner, app_id, is_primary FROM game_link_members"))) {
    return;
  }
  while (query.next()) {
    const QString groupId = query.value(0).toString();
    const QString key = query.value(1).toString() + QChar::Null + query.value(2).toString() +
                        QChar::Null + query.value(3).toString();
    m_groupForGame.insert(key, groupId);
    if (query.value(4).toBool()) {
      m_primaryForGroup.insert(groupId, key);
    }
  }
}

void UnifiedGameModel::loadLaunchActivity() {
  m_lastLaunchForGame.clear();
  QSqlQuery query(m_database);
  if (!query.exec(
          QStringLiteral("SELECT source, runner, app_id, last_launched FROM launch_activity"))) {
    return;
  }
  while (query.next()) {
    const QString key = query.value(0).toString() + QChar::Null + query.value(1).toString() +
                        QChar::Null + query.value(2).toString();
    m_lastLaunchForGame.insert(key, query.value(3).toLongLong());
  }
}

void UnifiedGameModel::loadOrganization() {
  m_organizationForGame.clear();
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT source, runner, app_id, completion_status, tags_json, pinned FROM game_organization"))) {
    return;
  }
  while (query.next()) {
    const QString key = query.value(0).toString() + QChar::Null + query.value(1).toString() +
                        QChar::Null + query.value(2).toString();
    QStringList tags;
    const QJsonArray values = QJsonDocument::fromJson(query.value(4).toByteArray()).array();
    for (const QJsonValue& value : values) {
      if (value.isString()) {
        tags.append(value.toString());
      }
    }
    m_organizationForGame.insert(key, {.status = normalizedStatus(query.value(3).toString()),
                                       .tags = tags,
                                       .pinned = query.value(5).toBool()});
  }
}

void UnifiedGameModel::loadNotes() {
  m_notesForGame.clear();
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "SELECT source, runner, app_id, note FROM game_notes"))) {
    return;
  }
  while (query.next()) {
    const QString note = query.value(3).toString();
    if (note.isEmpty()) continue;
    const QString key = query.value(0).toString() + QChar::Null + query.value(1).toString() +
                        QChar::Null + query.value(2).toString();
    m_notesForGame.insert(key, note);
  }
}

void UnifiedGameModel::loadCollections() {
  m_collectionNames.clear();
  m_collectionsForGame.clear();
  QSqlQuery query(m_database);
  if (query.exec(QStringLiteral("SELECT name FROM collections ORDER BY name COLLATE NOCASE"))) {
    while (query.next()) {
      m_collectionNames.append(query.value(0).toString());
    }
  }
  if (!query.exec(QStringLiteral(
          "SELECT collection_name, source, runner, app_id FROM collection_games ORDER BY "
          "collection_name COLLATE NOCASE"))) {
    return;
  }
  while (query.next()) {
    const QString key = query.value(1).toString() + QChar::Null + query.value(2).toString() +
                        QChar::Null + query.value(3).toString();
    m_collectionsForGame[key].append(query.value(0).toString());
  }
}

void UnifiedGameModel::setMetadata(GameMetadata* metadata) {
  if (m_metadata) disconnect(m_metadata, nullptr, this, nullptr);
  m_metadata = metadata;
  if (metadata) connect(metadata, &GameMetadata::entryChanged, this,
                       [this](const QString& key, const QVariantMap& previous) {
    const auto current = m_metadata->entry(key);
    QList<int> roles;
    const auto needsReview = [](const QVariantMap& value) {
      return !value.value("rejected").toBool() &&
             (value.value("igdbId").toLongLong() <= 0 || value.value("identityAmbiguous").toBool());
    };
    if (needsReview(previous) != needsReview(current)) roles.append(GameRoles::NeedsIdentification);
    if (previous.value("fallbackCover") != current.value("fallbackCover") ||
        previous.value("identityAmbiguous") != current.value("identityAmbiguous") ||
        previous.value("rejected") != current.value("rejected") ||
        previous.value("portrait") != current.value("portrait") ||
        (!current.value("portrait").toString().isEmpty() &&
         previous.value("portraitUpdated") != current.value("portraitUpdated")))
      roles.append(GameRoles::CoverPath);
    for (const auto& field : {std::pair{"rating", GameRoles::Rating},
                              std::pair{"ratingCount", GameRoles::RatingCount},
                              std::pair{"popularity", GameRoles::Popularity}}) {
      const int fallback = field.second == GameRoles::RatingCount ? 0 : -1;
      if (previous.value(field.first, fallback) != current.value(field.first, fallback))
        roles.append(field.second);
    }
    const auto confirmed = [](const QVariantMap& entry) {
      return !entry.value("identityAmbiguous").toBool() && !entry.value("rejected").toBool();
    };
    const auto genres = [&](const QVariantMap& entry) {
      return confirmed(entry) ? entry.value("genres").toStringList() : QStringList{};
    };
    const auto year = [&](const QVariantMap& entry) {
      return confirmed(entry) ? qMax(0, entry.value("year").toInt()) : 0;
    };
    if (genres(previous) != genres(current)) roles.append(GameRoles::Genres);
    if (year(previous) != year(current)) roles.append(GameRoles::Year);
    // An empty dataChanged role list means every role. Details-only changes
    // must not reload artwork, rebuild Home, or rescan the library filters.
    if (roles.isEmpty()) return;
    // Only the card whose own game changed, found through the index, not a library walk.
    const int row = m_unifiedIndexForKey.value(key, -1);
    if (row >= 0 && row < m_rowKeys.size() && m_rowKeys.at(row) == key)
      emit dataChanged(index(row), index(row), roles);
  });
  if (!m_rows.isEmpty())
    emit dataChanged(index(0), index(m_rows.size() - 1),
                     {GameRoles::CoverPath, GameRoles::Rating, GameRoles::RatingCount,
                      GameRoles::Popularity, GameRoles::Genres, GameRoles::Year, GameRoles::NeedsIdentification});
}
