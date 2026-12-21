#pragma once

#include "library/DiskUsageScanner.h"
#include "library/ReviewAvailability.h"

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <QHash>
#include <QSet>
#include <QSqlDatabase>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVector>
#include <functional>

class GameMetadata;

class UnifiedGameModel final : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(QStringList collectionNames READ collectionNames NOTIFY collectionsChanged)
  Q_PROPERTY(QStringList tagNames READ tagNames NOTIFY collectionsChanged)

public:
  explicit UnifiedGameModel(const QString& databasePath = {}, QObject* parent = nullptr);
  ~UnifiedGameModel() override;

  void setMetadata(GameMetadata* metadata);
  void setLaunchInspector(std::function<QVariantMap(const QVariantMap&)> inspect) { m_launchInspector = std::move(inspect); }
  void setLaunchSetupResolver(std::function<QVariantMap(const QVariantMap&)> resolver) {
    m_launchSetupResolver = std::move(resolver);
  }
  void setLaunchSetups(const QHash<QString,QVariantMap>& setups);
  void setReviewPlanContext(const QString& rommRoot, bool preferStandaloneEmulators);
  bool refreshSource(const QString& source);
  QStringList reviewKeysUnderPath(const QString& path) const;
  void recheckAvailability(const QStringList& keys = {});
  [[nodiscard]] qint64 lastReviewAvailabilityElapsedMs() const { return m_lastReviewAvailabilityElapsedMs; }
  [[nodiscard]] int lastReviewAvailabilityEntryCount() const { return m_lastReviewAvailabilityEntryCount; }
  void beginBatchUpdate();
  void endBatchUpdate();
  void addSourceModel(QAbstractItemModel* model);
  void setSourceEnabled(const QString& source, bool enabled);
  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  QVariantMap reviewGame(int row) const;
  QStringList reviewReasons(int row) const;
  QVariantList reviewReasonDetails(int row) const;
  bool repairCheckpoint(const QString& key, const QString& kind, bool restore);
  bool hasRepairCheckpoint(const QString& key, const QString& kind) const;
  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE bool setCustomCover(int row, const QUrl& sourceUrl);
  Q_INVOKABLE bool resetCustomCover(int row);
  Q_INVOKABLE bool setCustomArtwork(int row, const QString& kind, const QUrl& sourceUrl);
  Q_INVOKABLE bool resetCustomArtwork(int row, const QString& kind);
  // Group members for catalog matching, without filesystem checks or launch inspection.
  [[nodiscard]] QVariantList installationIdentities(int row) const;
  [[nodiscard]] bool hasLaunchableInstallation(int row) const;
  Q_INVOKABLE QVariantList installations(int row) const;
  Q_INVOKABLE QVariantMap preferredInstallation(int row) const;
  // The first library row that holds this source and app id, or -1. A hash lookup, so a
  // timer can call it every second without walking the library.
  [[nodiscard]] int rowForGame(const QString& source, const QString& appId) const;
  Q_INVOKABLE bool setPreferredInstallation(int row, const QString& source, const QString& runner,
                                            const QString& appId);
  Q_INVOKABLE QVariantList linkCandidates(int row, const QString& search) const;
  Q_INVOKABLE bool recordLaunch(int row, const QString& source, const QString& runner,
                                const QString& appId);
  // Takes back the last launch recordLaunch() wrote for this game while it is still the
  // newest, for a game that closed right after starting. True when it did.
  bool forgetLaunch(const QString& source, const QString& appId);
  Q_INVOKABLE bool linkGames(int row, const QString& source, const QString& runner,
                             const QString& appId);
  Q_INVOKABLE bool unlinkGames(int row);
  // Links two games the first time both are present, with the first one as the one that
  // plays. A pair is linked only once, so one the player unlinked stays apart.
  bool linkOnce(const QString& source, const QString& runner, const QString& appId,
                const QString& otherSource, const QString& otherRunner, const QString& otherAppId);
  Q_INVOKABLE bool setCompletionStatus(int row, const QString& status);
  // Keeps one game in the main library even when its system sits behind a console card.
  Q_INVOKABLE bool setPinned(int row, bool pinned);
  Q_INVOKABLE bool setTags(int row, const QString& tags);
  Q_INVOKABLE QString gameNote(int row) const;
  Q_INVOKABLE bool setGameNote(int row, const QString& note);
  void reloadNotes();
  Q_INVOKABLE void requestDiskUsage(int row);
  Q_INVOKABLE void requestAllDiskUsage();
  Q_INVOKABLE bool openInstallFolder(const QString& path) const;
  Q_INVOKABLE bool createCollection(const QString& name);
  Q_INVOKABLE bool deleteCollection(const QString& name);
  Q_INVOKABLE bool setCollectionMembership(int row, const QString& name, bool included);
  bool bulkOrganize(const QStringList& identities, const QVariantMap& changes);
  [[nodiscard]] QVariantList savedFilters() const;
  bool saveFilter(const QString& id, const QString& name, const QVariantMap& state);
  bool removeFilter(const QString& id);
  [[nodiscard]] QStringList collectionNames() const;
  [[nodiscard]] QStringList tagNames() const;

signals:
  void collectionsChanged();
  void savedFiltersChanged();
  void diskUsageInvalidated();

private slots:
  void refreshSourceErrors();
  void startReviewAvailability();
  void applyReviewAvailability();

private:
  struct SourceRow {
    QAbstractItemModel* model = nullptr;
    int row = -1;
  };
  [[nodiscard]] SourceRow mapRow(int row) const;
  [[nodiscard]] QString gameKey(const SourceRow& source) const;
  [[nodiscard]] SourceRow sourceForKey(const QString& key) const;
  [[nodiscard]] bool sourceEnabled(const SourceRow& source) const;
  [[nodiscard]] QVector<SourceRow> groupRows(const SourceRow& source) const;
  [[nodiscard]] QVariantMap gameMap(const SourceRow& source) const;
  void applyInstallationPathOverride(const QString& key, QVariantMap& installation) const;
  [[nodiscard]] bool installationAvailable(const QVariantMap& installation) const;
  int m_batchDepth = 0;
  bool m_rebuildPending = false;
  void rebuildRows();
  void scheduleReviewAvailability(bool all, const QStringList& keys = {});
  [[nodiscard]] QVector<ReviewAvailability::Entry> reviewAvailabilitySnapshot(
      const QSet<QString>& keys) const;
  void notifyReviewRows(const QSet<QString>& keys);
  bool openArtworkDatabase(const QString& path);
  void loadArtworkOverrides();
  void loadLinks();
  void loadLaunchActivity();
  void loadOrganization();
  void loadNotes();
  void loadUserFlags();
  void loadCollections();
  void updateCollectionMembership(const QString& key, const QString& collection, bool included);

  struct OrganizationState {
    QString status;
    QStringList tags;
    bool pinned = false;
  };

  mutable bool m_reviewIndexDirty = true;
  mutable QHash<QString,int> m_reviewTitleCounts;
  GameMetadata* m_metadata = nullptr;
  QHash<QString,QVariantMap> m_launchSetups;
  std::function<QVariantMap(const QVariantMap&)> m_launchInspector;
  std::function<QVariantMap(const QVariantMap&)> m_launchSetupResolver;
  QHash<QString, ReviewAvailability::Result> m_reviewAvailability;
  QHash<QString, QString> m_sourceErrors;
  QHash<QString, QAbstractItemModel*> m_modelForSource;
  QFutureWatcher<ReviewAvailability::Evaluation> m_reviewAvailabilityWatcher;
  QTimer m_reviewAvailabilityTimer;
  QString m_reviewRommRoot;
  quint64 m_reviewGeneration = 0;
  quint64 m_runningReviewGeneration = 0;
  qint64 m_lastReviewAvailabilityElapsedMs = 0;
  int m_lastReviewAvailabilityEntryCount = 0;
  bool m_reviewPreferStandaloneEmulators = false;
  bool m_reviewFullPending = true;
  bool m_reviewQueued = false;
  bool m_runningReviewFull = false;
  QSet<QString> m_runningReviewTargets;
  QSet<QString> m_reviewTargetKeys;
  QVector<QAbstractItemModel*> m_models;
  QSet<QString> m_disabledSources;
  QVector<SourceRow> m_rows;
  // The composed library as game keys, so a rebuild can tell whether anything the view can see
  // actually changed before it throws every card away.
  QStringList m_rowKeys;
  // Rebuilt with m_rows so linked-game lookups never walk every source model per role.
  QHash<QString, SourceRow> m_rowForKey;
  QHash<QString, QVector<SourceRow>> m_rowsForGroup;
  // Member game keys per linked group, so a rebuild notices an installation coming or going.
  QHash<QString, QStringList> m_groupMemberKeys;
  QHash<QString, int> m_unifiedIndexForKey;
  QHash<QString, int> m_unifiedIndexForGroup;
  // Source and app id without the runner, mapped to the first row that holds them.
  QHash<QString, int> m_unifiedIndexForSourceApp;
  // Each source row's library row, or -1, so a single-game change finds its card directly.
  QHash<const QAbstractItemModel*, QVector<int>> m_unifiedRowsForSource;
  // The source names each model reports, so a status change does not reread every game.
  QHash<const QAbstractItemModel*, QSet<QString>> m_sourcesForModel;
  QSqlDatabase m_database;
  QString m_connectionName;
  QString m_databasePath;
  QString m_artworkRoot;
  QHash<QString, QString> m_coverOverrides;
  QHash<QString, QString> m_heroOverrides;
  QHash<QString, QString> m_logoOverrides;
  QHash<QString, QString>* artworkOverrides(const QString& kind);
  void removeUnusedArtwork(const QString& path);
  QHash<QString, QString> m_groupForGame;
  QHash<QString, QString> m_primaryForGroup;
  QHash<QString, QString> m_preferredForGroup;
  QHash<QString, qint64> m_lastLaunchForGame;
  struct RecordedLaunch {
    QString source, runner, appId;
    qint64 previous = 0;
    qint64 launchedAt = 0;
  };
  // This session's last recorded launch of each game, by source and app id.
  QHash<QString, RecordedLaunch> m_recordedLaunches;
  QHash<QString, OrganizationState> m_organizationForGame;
  QHash<QString, QString> m_notesForGame;
  DiskUsageScanner m_diskUsage;
  QHash<QString, QVariantMap> m_userFlags;
  QHash<QString, QStringList> m_collectionsForGame;
  QStringList m_collectionNames;
};
