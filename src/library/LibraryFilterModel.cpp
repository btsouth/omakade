#include "library/LibraryFilterModel.h"
#include "launch/PlayRequest.h"

#include "library/ConsoleCatalog.h"
#include "library/PersonalDataRules.h"
#include "library/ReviewAvailability.h"
#include "library/SavedFilterRules.h"

#include "library/GameRoles.h"
#include "library/UnifiedGameModel.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <QRandomGenerator>
#include <QUuid>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>

namespace {
int sortRoleFor(LibraryFilterModel::SortMode mode) {
  switch (mode) {
  case LibraryFilterModel::SortMode::Rating: return GameRoles::Rating;
  case LibraryFilterModel::SortMode::Popularity: return GameRoles::Popularity;
  case LibraryFilterModel::SortMode::RecentlyPlayed: return GameRoles::LastPlayed;
  case LibraryFilterModel::SortMode::Playtime: return GameRoles::PlaytimeSeconds;
  case LibraryFilterModel::SortMode::Installed: return GameRoles::Installed;
  case LibraryFilterModel::SortMode::Size: return GameRoles::InstallBytes;
  default: return GameRoles::Title;
  }
}

// How many games the Recent view holds: the ones played last, not every game ever played.
constexpr int kRecentGames = 50;

bool gameIsInstalled(const QModelIndex& index) {
  // Matches availability filtering: a source without an Installed role is installed.
  const QVariant value = index.data(GameRoles::Installed);
  return !value.isValid() || value.toBool();
}
}

// Text as a search compares it: case folded, accents and trademark signs dropped. Other
// punctuation is a word break in `spaced` and dropped in `joined`, so "Spider-Man" is found
// by both "spider man" and "spiderman", and "Marvel's", curly apostrophe or straight, by
// "marvels" and "marvel's".
LibraryFilterModel::SearchForms LibraryFilterModel::searchForms(const QString& text) {
  QString plain = text;
  // Compatibility decomposition would spell the trademark sign out as the letters TM.
  for (const char16_t sign : {u'\u2122', u'\u2120', u'\u00AE', u'\u00A9'})
    plain.remove(QChar(sign));
  plain = plain.normalized(QString::NormalizationForm_KD).toCaseFolded();
  SearchForms forms;
  forms.spaced.reserve(plain.size());
  forms.joined.reserve(plain.size());
  for (const QChar character : std::as_const(plain)) {
    if (character.isMark())
      continue;
    if (character.isLetterOrNumber()) {
      forms.spaced.append(character);
      forms.joined.append(character);
    } else {
      forms.spaced.append(QLatin1Char(' '));
      if (character.isSpace())
        forms.joined.append(QLatin1Char(' '));
    }
  }
  forms.spaced = forms.spaced.simplified();
  forms.joined = forms.joined.simplified();
  return forms;
}

LibraryFilterModel::LibraryFilterModel(QObject* parent)
    : QSortFilterProxyModel(parent), m_cardSystems(ConsoleCatalog::defaultCardSystems()) {
  setDynamicSortFilter(true);
  setSortRole(activeSortRole());
  sort(0);
}

void LibraryFilterModel::refreshFilteredRows() {
  const bool hadConsoleCards = hasConsoleCards();
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  if (hadConsoleCards != hasConsoleCards())
    emit consoleNavigationChanged();
}

bool LibraryFilterModel::affectsActiveFilters(const QList<int>& roles) const {
  return (roles.contains(GameRoles::Hidden) && (!m_showHidden || m_mode == Mode::Hidden)) ||
         (m_mode == Mode::Favorites && roles.contains(GameRoles::Favorite)) ||
         (m_mode == Mode::Recent && roles.contains(GameRoles::Recent)) ||
         (m_availability != Availability::AllGames && roles.contains(GameRoles::Installed)) ||
         (!m_searchText.isEmpty() && (roles.contains(GameRoles::Title) ||
                                      roles.contains(GameRoles::Subtitle) ||
                                      roles.contains(GameRoles::Tags))) ||
         (!m_completionFilter.isEmpty() && roles.contains(GameRoles::CompletionStatus)) ||
         (!m_collectionFilter.isEmpty() && roles.contains(GameRoles::Collections)) ||
         (!m_tagFilter.isEmpty() && roles.contains(GameRoles::Tags)) ||
         (!m_genreFilter.isEmpty() && roles.contains(GameRoles::Genres)) ||
         (!m_decadeFilter.isEmpty() && roles.contains(GameRoles::Year)) ||
         reviewFilterAffected(roles);
}

bool LibraryFilterModel::reviewFilterAffected(const QList<int>& roles) const {
  if (m_reviewFilter.isEmpty())
    return false;
  if (roles.contains(GameRoles::ReviewReasons) || roles.contains(GameRoles::ReasonDetails))
    return true;
  if (m_reviewFilter == QStringLiteral("duplicates"))
    return roles.contains(GameRoles::Title);
  if (m_reviewFilter == QStringLiteral("either"))
    return roles.contains(GameRoles::CoverPath) || roles.contains(GameRoles::NeedsIdentification);
  if (m_reviewFilter == QStringLiteral("artwork"))
    return roles.contains(GameRoles::CoverPath);
  if (m_reviewFilter == QStringLiteral("identification"))
    return roles.contains(GameRoles::NeedsIdentification);
  return roles.contains(GameRoles::Installed);
}

void LibraryFilterModel::setSourceModel(QAbstractItemModel* source) {
  if (source == sourceModel())
    return;
  if (sourceModel() != nullptr)
    disconnect(sourceModel(), nullptr, this, nullptr);

  clearSelection();
  m_searchCache.clear();
  auto hadConsoleCardsBefore = std::make_shared<bool>(hasConsoleCards());
  auto previousRecentCutoff = std::make_shared<qint64>(m_recentCutoff);
  if (source != nullptr) {
    // Update cached search keys and system counts BEFORE QSortFilterProxyModel handles the
    // source signal so filterAcceptsRow sees current counts during Qt's own modelReset /
    // rowsInserted / rowsRemoved pass, without emitting a redundant layoutChanged() on top of
    // modelReset (which leaves orphaned ghost delegates in Qt 6 GridView).
    const auto prepareForSourceChange = [this, hadConsoleCardsBefore, previousRecentCutoff] {
      *hadConsoleCardsBefore = hasConsoleCards();
      *previousRecentCutoff = m_recentCutoff;
      m_searchCache.clear();
      recountSystems();
    };
    connect(source, &QAbstractItemModel::modelReset, this, prepareForSourceChange);
    connect(source, &QAbstractItemModel::rowsInserted, this, prepareForSourceChange);
    connect(source, &QAbstractItemModel::rowsRemoved, this, prepareForSourceChange);
    connect(source, &QAbstractItemModel::rowsMoved, this, prepareForSourceChange);
    connect(source, &QAbstractItemModel::layoutChanged, this, prepareForSourceChange);
    connect(source, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& first, const QModelIndex& last, const QList<int>& roles) {
      if (!roles.isEmpty() && !roles.contains(GameRoles::Title) &&
          !roles.contains(GameRoles::Subtitle) && !roles.contains(GameRoles::Tags))
        return;
      if (!first.isValid() || !last.isValid()) {
        m_searchCache.clear();
        return;
      }
      for (int row = first.row(); row <= last.row() && row < m_searchCache.size(); ++row)
        m_searchCache[row].reset();
    });
  }
  QSortFilterProxyModel::setSourceModel(source);
  if (source != nullptr) {
    const auto syncAfterSourceChange = [this, hadConsoleCardsBefore, previousRecentCutoff](bool rowsDelta) {
      const bool hadConsoleCards = *hadConsoleCardsBefore;
      refreshLibrarySources();
      emit metadataOptionsChanged();
      if (rowsDelta && (!m_portalSystems.isEmpty() || hadConsoleCards != hasConsoleCards() ||
                        (m_mode == Mode::Recent && m_recentCutoff != *previousRecentCutoff))) {
        refreshFilteredRows();
      }
      if (m_sortMode == SortMode::Size) {
        if (auto* games = qobject_cast<UnifiedGameModel*>(sourceModel())) {
          games->requestAllDiskUsage();
        }
      }
      if (hadConsoleCards != hasConsoleCards())
        emit consoleNavigationChanged();
    };
    connect(source, &QAbstractItemModel::modelReset, this, [syncAfterSourceChange] {
      syncAfterSourceChange(false);
    });
    connect(source, &QAbstractItemModel::rowsInserted, this, [syncAfterSourceChange] {
      syncAfterSourceChange(true);
    });
    connect(source, &QAbstractItemModel::rowsRemoved, this, [syncAfterSourceChange] {
      syncAfterSourceChange(true);
    });
    connect(source, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
      if (roles.isEmpty() || roles.contains(GameRoles::System) ||
          roles.contains(GameRoles::Source) || roles.contains(GameRoles::IsPortal) ||
          roles.contains(GameRoles::LinkedSources)) {
        rebuildProxy();
        return;
      }
      if (affectsActiveFilters(roles)) {
        refreshFilteredRows();
      } else if (m_mode == Mode::Recent && roles.contains(GameRoles::LastPlayed) &&
                 !m_lastPlayedRefreshQueued) {
        // A playtime refresh can report many played times one row at a time.
        // Explicit launches also report Recent and refresh the cutoff immediately.
        m_lastPlayedRefreshQueued = true;
        QMetaObject::invokeMethod(this, [this] {
          m_lastPlayedRefreshQueued = false;
          if (m_mode == Mode::Recent) {
            refreshFilteredRows();
            emit metadataOptionsChanged();
          }
        }, Qt::QueuedConnection);
      }
      const bool hiddenChanged = roles.contains(GameRoles::Hidden);
      if (hiddenChanged && !m_showHidden && m_mode != Mode::Hidden)
        refreshLibrarySources();
      if (hiddenChanged || roles.contains(GameRoles::Genres) || roles.contains(GameRoles::Year))
        emit metadataOptionsChanged();
    });
  }
  rebuildProxy();
  if (auto* games = qobject_cast<UnifiedGameModel*>(source)) {
    connect(games, &QAbstractItemModel::modelReset, this, &LibraryFilterModel::reconcileSelection);
    connect(games, &UnifiedGameModel::savedFiltersChanged, this, &LibraryFilterModel::savedFiltersChanged);
    connect(games, &UnifiedGameModel::diskUsageInvalidated, this, [this, games] {
      if (m_sortMode == SortMode::Size) {
        games->requestAllDiskUsage();
      }
    });
    connect(games, &UnifiedGameModel::collectionsChanged, this, [this] {
      emit organizationNamesChanged();
      emit savedFiltersChanged();
    });
  }
  emit organizationNamesChanged();
  emit savedFiltersChanged();
}

namespace {
QString selectionKey(const QVariantMap& game) {
  return game.value("source").toString() + QChar::Null + game.value("runner").toString()
      + QChar::Null + game.value("appId").toString();
}
}

bool LibraryFilterModel::isSelected(int row) const {
  if (row < 0 || row >= rowCount()) return false;
  for (const auto& member : installations(row)) if (m_selectedIdentities.contains(selectionKey(member.toMap()))) return true;
  return false;
}

void LibraryFilterModel::toggleSelection(int row) {
  if (row < 0 || row >= rowCount()) return;
  if (isSelected(row)) {
    for (const auto& member : installations(row)) m_selectedIdentities.remove(selectionKey(member.toMap()));
  } else m_selectedIdentities.insert(selectionKey(get(row)));
  ++m_selectionRevision;
  emit selectionChanged();
}

void LibraryFilterModel::selectAllFiltered() {
  for (int row = 0; row < rowCount(); ++row) if (!isSelected(row)) m_selectedIdentities.insert(selectionKey(get(row)));
  ++m_selectionRevision;
  emit selectionChanged();
}

void LibraryFilterModel::clearSelection() {
  m_selectedIdentities.clear();
  ++m_selectionRevision;
  emit selectionChanged();
}

void LibraryFilterModel::reconcileSelection() {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  if (games) for (int row = 0; row < games->rowCount(); ++row) {
    bool found = false;
    for (const auto& member : games->installations(row)) {
      const QString key = selectionKey(member.toMap());
      if (!m_selectedIdentities.contains(key)) continue;
      if (found) m_selectedIdentities.remove(key);
      found = true;
    }
  }
  ++m_selectionRevision;
  emit selectionChanged();
}

bool LibraryFilterModel::applyBulkChanges(const QVariantMap& changes) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  const int count = selectionCount();
  const bool okay = games && games->bulkOrganize(m_selectedIdentities.values(), changes);
  m_bulkMessage = okay ? QStringLiteral("Updated %1 selected games").arg(count)
      : QStringLiteral("Nothing changed. Check the values and storage, or clear and reselect games if an entry is no longer available.");
  if (okay) clearSelection();
  emit bulkMessageChanged();
  return okay;
}

namespace {
// A saved filter's sources: a list today, a single string in filters saved by earlier builds.
QStringList savedSources(const QVariantMap& state) {
  const QVariant value = state.value(QStringLiteral("source"));
  if (value.metaType().id() == QMetaType::QString) {
    const QString single = value.toString();
    return single.isEmpty() ? QStringList{} : QStringList{single};
  }
  QStringList sources;
  for (const QVariant& entry : value.toList()) {
    if (entry.metaType().id() != QMetaType::QString) return {};
    sources.append(entry.toString());
  }
  return value.metaType().id() == QMetaType::QStringList ? value.toStringList() : sources;
}

// A filter saved as Emulated before Lichii joined the group still means Emulated.
QVariantMap withCurrentEmulatorGroup(QVariantMap state) {
  QStringList sources = savedSources(state);
  QStringList before = LibraryFilterModel::emulatorSources();
  before.removeAll(QStringLiteral("Lichii"));
  const bool emulated =
      std::all_of(before.cbegin(), before.cend(), [&sources](const QString& source) {
        return sources.contains(source, Qt::CaseInsensitive);
      });
  if (emulated && !sources.contains(QStringLiteral("Lichii"), Qt::CaseInsensitive)) {
    sources.append(QStringLiteral("Lichii"));
    state.insert(QStringLiteral("source"), sources);
  }
  return state;
}
}  // namespace

void LibraryFilterModel::setSavedFilterMessage(const QString& value) {
  m_savedFilterMessage = value;
  emit savedFilterMessageChanged();
}

QVariantMap LibraryFilterModel::filterState() const {
  const int version = m_sortMode == SortMode::Size ? 4 : (m_reviewFilter.isEmpty() ? 2 : 3);
  QVariantMap state{{"version", version},
          {"search", m_searchText},
          {"mode", int(m_mode)},
          {"sort", int(m_sortMode)},
          {"availability", int(m_availability)},
          {"showHidden", m_showHidden},
          {"source", m_sourceFilters},
          {"status", m_completionFilter},
          {"collection", m_collectionFilter},
          {"tag", m_tagFilter},
          {"genre", m_genreFilter},
          {"decade", m_decadeFilter},
          {"platform", m_platformFilter},
          {"console", m_consoleFilter}};
  if (version >= 3) state.insert("review", m_reviewFilter);
  return state;
}

bool LibraryFilterModel::validFilterState(const QVariantMap& state) {
  return SavedFilterRules::valid(QJsonObject::fromVariantMap(state));
}

QString LibraryFilterModel::filterWarning(const QVariantMap& state) const {
  if (!validFilterState(state)) return QStringLiteral("This saved filter has an unsupported format.");
  QStringList missing;
  const QString collection = state.value("collection").toString();
  const QString tag = state.value("tag").toString();
  if (!collection.isEmpty() && !collectionNames().contains(collection, Qt::CaseInsensitive)) missing << "collection: " + collection;
  if (!tag.isEmpty() && !tagNames().contains(tag, Qt::CaseInsensitive)) missing << "tag: " + tag;
  const QString genre = state.value("genre").toString();
  const QString decade = state.value("decade").toString();
  const QString platform = state.value("platform").toString();
  if (!genre.isEmpty() && !genreNames().contains(genre, Qt::CaseInsensitive))
    missing << "genre: " + genre;
  if (!decade.isEmpty() && !decadeNames().contains(decade))
    missing << "decade: " + decade;
  if (!platform.isEmpty() && !platformNames().contains(platform))
    missing << "platform: " + platform;
  return missing.isEmpty() ? QString{} : QStringLiteral("Not currently available (%1). These criteria remain applied.").arg(missing.join(", "));
}

QVariantList LibraryFilterModel::savedFilters() const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  QVariantList result = games ? games->savedFilters() : QVariantList{};
  for (auto& value : result) {
    auto entry = value.toMap();
    entry.insert("warning", filterWarning(entry.value("state").toMap()));
    value = entry;
  }
  return result;
}

QString LibraryFilterModel::saveCurrentFilter(const QString& value) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  const QString name = value.trimmed().normalized(QString::NormalizationForm_C);
  if (!games || savedFilters().size() >= PersonalDataRules::kMaxSavedFilters || name.isEmpty() ||
      name.size() > PersonalDataRules::kMaxFilterNameLength ||
      PersonalDataRules::hasControlCharacters(name) || !validFilterState(filterState())) {
    setSavedFilterMessage("Use a name of 1 to 100 characters; up to 500 filters can be saved."); return {};
  }
  const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  if (!games->saveFilter(id, name, filterState())) {
    setSavedFilterMessage("Could not save. Choose a unique name and check available storage."); return {};
  }
  setSavedFilterMessage("Saved " + name);
  return id;
}

bool LibraryFilterModel::renameSavedFilter(const QString& id, const QString& value) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  const QString name = value.trimmed().normalized(QString::NormalizationForm_C);
  if (games && !name.isEmpty() && name.size() <= PersonalDataRules::kMaxFilterNameLength &&
      !PersonalDataRules::hasControlCharacters(name)) {
    for (const auto& entry : games->savedFilters()) {
      const auto saved = entry.toMap();
      if (saved.value("id").toString() == id && games->saveFilter(id, name, saved.value("state").toMap())) {
        setSavedFilterMessage("Renamed " + name); return true;
      }
    }
  }
  setSavedFilterMessage("Could not rename. Use a unique name of 1 to 100 characters."); return false;
}

bool LibraryFilterModel::removeSavedFilter(const QString& id) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  const bool removed = games && games->removeFilter(id);
  setSavedFilterMessage(removed ? "Saved filter deleted" : "Could not delete this saved filter");
  return removed;
}

bool LibraryFilterModel::applySavedFilter(const QString& id) {
  for (const auto& entry : savedFilters()) {
    const auto saved = entry.toMap();
    if (saved.value("id").toString() != id) continue;
    const auto state = saved.value("state").toMap();
    if (!validFilterState(state)) break;
    applyFilterState(withCurrentEmulatorGroup(state));
    setSavedFilterMessage(saved.value("warning").toString());
    return true;
  }
  setSavedFilterMessage("This saved filter is missing or has an unsupported format.");
  return false;
}

bool LibraryFilterModel::applyFilterState(const QVariantMap& state) {
  if (!validFilterState(state))
    return false;
  // Change the full query before invalidating so observers never see a partially applied view.
  updateSearchWords(state.value("search").toString());
  m_mode = Mode(state.value("mode").toInt());
  m_sortMode = SortMode(state.value("sort").toInt());
  m_availability = Availability(state.value("availability").toInt());
  m_showHidden = state.value("showHidden").toBool();
  m_sourceFilters = savedSources(state);
  m_completionFilter = state.value("status").toString();
  m_collectionFilter = state.value("collection").toString();
  m_tagFilter = state.value("tag").toString();
  m_genreFilter = state.value("genre").toString();
  m_decadeFilter = state.value("decade").toString();
  m_platformFilter = state.value("platform").toString();
  m_reviewFilter = state.value("review").toString();
  m_consoleFilter = state.value("console").toString();
  setSortRole(activeSortRole());
  if (m_sortMode == SortMode::Size) {
    if (auto* games = qobject_cast<UnifiedGameModel*>(sourceModel())) {
      games->requestAllDiskUsage();
    }
  }
  recountSystems();
  invalidate();
  sort(0);
  refreshLibrarySources();
  emit searchTextChanged();
  emit modeChanged();
  emit sortModeChanged();
  emit availabilityChanged();
  emit showHiddenChanged();
  emit sourceFilterChanged();
  emit organizationFilterChanged();
  emit consoleNavigationChanged();
  return true;
}
int LibraryFilterModel::revealGame(const QString& source, const QString& runner,
                                   const QString& appId) {
  auto state = filterState();
  for (const auto* field :
       {"search", "status", "collection", "tag", "genre", "decade", "platform", "console"})
    state[field] = "";
  if (m_sortMode == SortMode::Size) {
    state["version"] = 4;
    state["review"] = "";
  } else {
    state.remove("review");
    state["version"] = 2;
  }
  state["source"] = QStringList{};
  state["mode"] = 0;
  state["availability"] = 1;
  state["showHidden"] = false;
  // Temporarily flatten cards so any individual installation can be resolved.
  const bool portals = m_consolePortalsEnabled;
  m_consolePortalsEnabled = false;
  applyFilterState(state);
  const int found = indexOf(source, runner, appId);
  const QString system = found >= 0 ? get(found).value("system").toString() : QString();
  m_consolePortalsEnabled = portals;
  m_consoleFilter = system;
  rebuildProxy();
  emit consoleNavigationChanged();
  return indexOf(source, runner, appId);
}

int LibraryFilterModel::pickRandomGame() {
  QList<QPair<int, QString>> eligible;
  for (int row = 0; row < rowCount(); ++row) {
    if (!preferredInstallation(row).value(QStringLiteral("launchAvailable")).toBool()) continue;
    const QVariantMap game = get(row);
    const QString identity = QString::fromUtf8(QJsonDocument(QJsonArray{
        game.value(QStringLiteral("source")).toString(),
        game.value(QStringLiteral("runner")).toString(),
        game.value(QStringLiteral("appId")).toString()}).toJson(QJsonDocument::Compact));
    eligible.append({row, identity});
  }
  if (eligible.isEmpty()) return -1;
  if (eligible.size() > 1) {
    eligible.removeIf([this](const auto& entry) { return entry.second == m_lastRandomIdentity; });
  }
  const auto& chosen = eligible.at(QRandomGenerator::global()->bounded(int(eligible.size())));
  m_lastRandomIdentity = chosen.second;
  return chosen.first;
}

QVariant LibraryFilterModel::data(const QModelIndex& item, int role) const {
  const QModelIndex source = mapToSource(item);
  if (role == GameRoles::Subtitle && source.data(GameRoles::IsPortal).toBool()) {
    const int count = m_filteredSystemCounts.value(ConsoleCatalog::idFor(source.data(GameRoles::System).toString()));
    return count == 1 ? QStringLiteral("1 game") : QStringLiteral("%1 games").arg(count);
  }
  return QSortFilterProxyModel::data(item, role);
}

// Recently played is listed newest first whatever the library is sorted by, so the role
// that re-sorts a row on change is the last played time there.
int LibraryFilterModel::activeSortRole() const {
  return m_mode == Mode::Recent ? int(GameRoles::LastPlayed) : sortRoleFor(m_sortMode);
}

LibraryFilterModel::SortMode LibraryFilterModel::sortMode() const { return m_sortMode; }

void LibraryFilterModel::setSortMode(SortMode value) {
  if (m_sortMode == value) {
    return;
  }
  m_sortMode = value;
  setSortRole(activeSortRole());
  if (m_sortMode == SortMode::Size) {
    if (auto* games = qobject_cast<UnifiedGameModel*>(sourceModel())) {
      games->requestAllDiskUsage();
    }
  }
  const bool hadConsoleCards = hasConsoleCards();
  recountSystems();
  emit metadataOptionsChanged();
  invalidate();
  if (m_sortMode == SortMode::Size) {
    if (auto* games = qobject_cast<UnifiedGameModel*>(sourceModel())) {
      games->requestAllDiskUsage();
    }
  }
  if (hadConsoleCards != hasConsoleCards())
    emit consoleNavigationChanged();
  sort(0);
  emit sortModeChanged();
}

LibraryFilterModel::Availability LibraryFilterModel::availability() const { return m_availability; }

void LibraryFilterModel::setAvailability(Availability value) {
  if (m_availability == value) {
    return;
  }
  m_availability = value;
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  emit availabilityChanged();
}

bool LibraryFilterModel::showHidden() const { return m_showHidden; }

void LibraryFilterModel::setShowHidden(bool value) {
  if (m_showHidden == value) {
    return;
  }
  m_showHidden = value;
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  refreshLibrarySources();
  emit showHiddenChanged();
}

QStringList LibraryFilterModel::emulatorSources() {
  return {QStringLiteral("RomM"), QStringLiteral("RetroArch"), QStringLiteral("Dolphin"),
          QStringLiteral("Ryujinx"), QStringLiteral("Cemu"), QStringLiteral("Xenia"),
          QStringLiteral("PCSX2"), QStringLiteral("RPCS3"), QStringLiteral("PPSSPP"),
          QStringLiteral("shadPS4"), QStringLiteral("melonDS"), QStringLiteral("Kyty"),
          QStringLiteral("Lichii")};
}

QString LibraryFilterModel::sourceFilter() const {
  if (m_sourceFilters.isEmpty()) {
    return {};
  }
  if (sourcesSelected(emulatorSources()) && m_sourceFilters.size() == emulatorSources().size()) {
    return QStringLiteral("Emulated");
  }
  return m_sourceFilters.constFirst();
}

void LibraryFilterModel::setSourceFilter(const QString& value) {
  const QString normalized = value.trimmed();
  if (normalized.isEmpty()) {
    setSourceFilters({});
  } else if (normalized.compare(QStringLiteral("Emulated"), Qt::CaseInsensitive) == 0) {
    setSourceFilters(emulatorSources());
  } else {
    setSourceFilters({normalized});
  }
}

QStringList LibraryFilterModel::sourceFilters() const { return m_sourceFilters; }

bool LibraryFilterModel::sourceSelected(const QString& source) const {
  return std::any_of(m_sourceFilters.cbegin(), m_sourceFilters.cend(), [&source](const QString& selected) {
    return selected.compare(source, Qt::CaseInsensitive) == 0;
  });
}

bool LibraryFilterModel::sourcesSelected(const QStringList& sources) const {
  return !sources.isEmpty() && std::all_of(sources.cbegin(), sources.cend(),
                                           [this](const QString& source) { return sourceSelected(source); });
}

void LibraryFilterModel::toggleSource(const QString& source) {
  QStringList next = m_sourceFilters;
  if (sourceSelected(source)) {
    next.removeIf([&source](const QString& selected) { return selected.compare(source, Qt::CaseInsensitive) == 0; });
  } else {
    next.append(source.trimmed());
  }
  setSourceFilters(next);
}

void LibraryFilterModel::toggleSources(const QStringList& sources) {
  QStringList next = m_sourceFilters;
  const bool allSelected = sourcesSelected(sources);
  for (const QString& source : sources) {
    next.removeIf([&source](const QString& selected) { return selected.compare(source, Qt::CaseInsensitive) == 0; });
    if (!allSelected) {
      next.append(source);
    }
  }
  setSourceFilters(next);
}

void LibraryFilterModel::setSourceFilters(const QStringList& value) {
  QStringList normalized;
  for (const QString& entry : value) {
    const QString trimmed = entry.trimmed();
    if (!trimmed.isEmpty() && !normalized.contains(trimmed, Qt::CaseInsensitive)) {
      normalized.append(trimmed);
    }
  }
  if (m_sourceFilters == normalized) {
    return;
  }
  m_sourceFilters = normalized;
  const bool leftConsole = !m_consoleFilter.isEmpty();
  if (leftConsole) {
    m_consoleFilter.clear();
  }
  if (leftConsole) {
    rebuildProxy();
  } else {
    beginFilterChange();
    recountSystems();
    endFilterChange(Direction::Rows);
  }
  emit sourceFilterChanged();
  emit consoleNavigationChanged();
}

QString LibraryFilterModel::completionFilter() const { return m_completionFilter; }

void LibraryFilterModel::setCompletionFilter(const QString& value) {
  const QString normalized = value.trimmed().toLower();
  if (m_completionFilter == normalized) {
    return;
  }
  m_completionFilter = normalized;
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  emit organizationFilterChanged();
}

QString LibraryFilterModel::collectionFilter() const { return m_collectionFilter; }

void LibraryFilterModel::setCollectionFilter(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_collectionFilter.compare(normalized, Qt::CaseInsensitive) == 0) {
    return;
  }
  m_collectionFilter = normalized;
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  emit organizationFilterChanged();
}

QString LibraryFilterModel::tagFilter() const { return m_tagFilter; }

void LibraryFilterModel::setTagFilter(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_tagFilter.compare(normalized, Qt::CaseInsensitive) == 0) {
    return;
  }
  m_tagFilter = normalized;
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  emit organizationFilterChanged();
}

QString LibraryFilterModel::platformFor(const QModelIndex& index) {
  const QString system = index.data(GameRoles::System).toString();
  return system.isEmpty() ? QStringLiteral("PC") : ConsoleCatalog::displayNameFor(system);
}

QStringList LibraryFilterModel::metadataOptions(int role) const {
  QStringList values;
  if (!sourceModel())
    return values;
  for (int row = 0; row < sourceModel()->rowCount(); ++row) {
    const auto index = sourceModel()->index(row, 0);
    if (index.data(GameRoles::IsPortal).toBool() || index.data(GameRoles::Hidden).toBool())
      continue;
    if (role == GameRoles::Genres)
      values.append(index.data(role).toStringList());
    else if (role == GameRoles::Year) {
      const int year = index.data(role).toInt();
      if (year >= 1000 && year < 3000)
        values.append(QString::number(year / 10 * 10) + "s");
    } else
      values.append(platformFor(index));
  }
  values.removeAll(QString());
  values.removeDuplicates();
  values.sort(Qt::CaseInsensitive);
  return values;
}
QStringList LibraryFilterModel::genreNames() const { return metadataOptions(GameRoles::Genres); }
QStringList LibraryFilterModel::decadeNames() const { return metadataOptions(GameRoles::Year); }
QStringList LibraryFilterModel::platformNames() const { return metadataOptions(GameRoles::System); }
QStringList LibraryFilterModel::librarySources() const { return m_librarySources; }
void LibraryFilterModel::refreshLibrarySources() {
  // Hidden games count only where they show, so a source whose games are all
  // hidden does not offer an empty grid.
  const bool withHidden = m_mode == Mode::Hidden || m_showHidden;
  QStringList values;
  for (int row = 0; sourceModel() && row < sourceModel()->rowCount(); ++row) {
    const auto index = sourceModel()->index(row, 0);
    if (index.data(GameRoles::IsPortal).toBool() || (!withHidden && index.data(GameRoles::Hidden).toBool()))
      continue;
    values.append(index.data(GameRoles::Source).toString());
    values.append(index.data(GameRoles::LinkedSources).toString().split(QStringLiteral(" + ")));
  }
  values.removeAll(QString());
  values.removeDuplicates();
  values.sort(Qt::CaseInsensitive);
  if (values == m_librarySources)
    return;
  m_librarySources = values;
  emit librarySourcesChanged();
}
void LibraryFilterModel::setGenreFilter(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_genreFilter == normalized)
    return;
  m_genreFilter = normalized;
  rebuildProxy();
  emit organizationFilterChanged();
}
void LibraryFilterModel::setDecadeFilter(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_decadeFilter == normalized)
    return;
  if (!normalized.isEmpty() && !QRegularExpression("^[12][0-9]{2}0s$").match(normalized).hasMatch())
    return;
  m_decadeFilter = normalized;
  rebuildProxy();
  emit organizationFilterChanged();
}
void LibraryFilterModel::setReviewFilter(const QString& value) {
  if (m_reviewFilter == value ||
      !QStringList{"", "identification", "artwork", "either", "unavailable", "missing-file",
                   "missing-storage", "runtime", "source-error", "duplicates"}.contains(value))
    return;
  m_reviewFilter = value;
  rebuildProxy();
  emit organizationFilterChanged();
}
void LibraryFilterModel::setPlatformFilter(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_platformFilter == normalized)
    return;
  m_platformFilter = normalized;
  rebuildProxy();
  emit organizationFilterChanged();
}

QStringList LibraryFilterModel::collectionNames() const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  return games == nullptr ? QStringList{} : games->collectionNames();
}

QStringList LibraryFilterModel::cardSystems() const { return m_cardSystems; }

void LibraryFilterModel::setCardSystems(const QStringList& value) {
  QStringList normalized;
  for (const QString& system : value) {
    const QString id = ConsoleCatalog::idFor(system);
    if (!id.isEmpty() && !normalized.contains(id)) {
      normalized.append(id);
    }
  }
  if (m_cardSystems == normalized) {
    return;
  }
  m_cardSystems = normalized;
  if (!m_consoleFilter.isEmpty() && !m_cardSystems.contains(m_consoleFilter)) {
    m_consoleFilter.clear();
  }
  recountSystems();
  rebuildProxy();
  emit consoleNavigationChanged();
}

QStringList LibraryFilterModel::fixedCardSystems() const { return m_fixedCardSystems; }

void LibraryFilterModel::setFixedCardSystems(const QStringList& value) {
  if (m_fixedCardSystems == value) return;
  m_fixedCardSystems = value;
  rebuildProxy();
  emit consoleNavigationChanged();
}

bool LibraryFilterModel::expandConsoles() const { return m_expandConsoles; }

void LibraryFilterModel::setExpandConsoles(bool value) {
  if (m_expandConsoles == value) {
    return;
  }
  m_expandConsoles = value;
  rebuildProxy();
  emit consoleNavigationChanged();
}

int LibraryFilterModel::consoleExpandLimit() const { return m_consoleExpandLimit; }

void LibraryFilterModel::setConsoleExpandLimit(int value) {
  value = qMax(1, value);
  if (m_consoleExpandLimit == value) {
    return;
  }
  m_consoleExpandLimit = value;
  if (m_expandConsoles) {
    rebuildProxy();
  }
  emit consoleNavigationChanged();
}

bool LibraryFilterModel::hasConsoleCards() const {
  return m_singleSourceSystem.isEmpty() && m_consolePortalsEnabled && m_consoleFilter.isEmpty() &&
         std::any_of(m_systemCounts.keyBegin(), m_systemCounts.keyEnd(),
                     [this](const QString& system) { return m_systemCounts.value(system, 0) > 0; });
}

bool LibraryFilterModel::setPinned(int row, bool pinned) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount() &&
         games->setPinned(mapToSource(index(row, 0)).row(), pinned);
}

// Counts are based on visible members, including the active library filters.
void LibraryFilterModel::recountSystems() {
  m_portalSystems.clear();
  m_systemCounts.clear();
  m_filteredSystemCounts.clear();
  m_singleSourceSystem.clear();
  QSet<QString> selectedSourceSystems;
  m_recentCutoff = 0;
  const QAbstractItemModel* source = sourceModel();
  if (source == nullptr) {
    return;
  }
  if (m_mode == Mode::Recent) {
    // Recent is the games played last, so it ends at the play time of the last one that
    // fits. Games tied with it stay in.
    QVector<qint64> played;
    for (int row = 0; row < source->rowCount(); ++row) {
      const QModelIndex game = source->index(row, 0);
      const qint64 lastPlayed = game.data(GameRoles::LastPlayed).toLongLong();
      if (lastPlayed <= 0 || game.data(GameRoles::IsPortal).toBool() ||
          (!m_showHidden && game.data(GameRoles::Hidden).toBool()))
        continue;
      played.append(lastPlayed);
    }
    if (played.size() > kRecentGames) {
      std::nth_element(played.begin(), played.begin() + (kRecentGames - 1), played.end(),
                       std::greater<qint64>());
      m_recentCutoff = played.at(kRecentGames - 1);
    }
  }
  for (int row = 0; row < source->rowCount(); ++row) {
    const QModelIndex game = source->index(row, 0);
    if (game.data(GameRoles::IsPortal).toBool()) {
      m_portalSystems.insert(ConsoleCatalog::idFor(game.data(GameRoles::System).toString()));
      continue;
    }
    const QString system = ConsoleCatalog::idFor(game.data(GameRoles::System).toString());
    if (!system.isEmpty()) {
      // Count the source's systems before search/favorites filtering, so those
      // filters cannot unexpectedly flatten a multi-system source.
      if (m_sourceFilters.size() == 1 &&
          (sourceSelected(game.data(GameRoles::Source).toString()) ||
           game.data(GameRoles::LinkedSources).toString().split(QStringLiteral(" + "))
               .contains(m_sourceFilters.first(), Qt::CaseInsensitive)))
        selectedSourceSystems.insert(system);
      m_systemCounts[system] += 1;
      if (matchesGameFilters(game)) m_filteredSystemCounts[system] += 1;
    }
  }
  if (selectedSourceSystems.size() == 1)
    m_singleSourceSystem = *selectedSourceSystems.cbegin();
}

bool LibraryFilterModel::systemExpanded(const QString& system) const {
  return (!m_singleSourceSystem.isEmpty() && system == m_singleSourceSystem) ||
         (m_expandConsoles && !m_fixedCardSystems.contains(system));
}

bool LibraryFilterModel::consolePortalsEnabled() const { return m_consolePortalsEnabled; }

void LibraryFilterModel::setConsolePortalsEnabled(bool value) {
  if (m_consolePortalsEnabled == value) {
    return;
  }
  m_consolePortalsEnabled = value;
  if (!value) {
    m_consoleFilter.clear();
  }
  rebuildProxy();
  emit consoleNavigationChanged();
}

QString LibraryFilterModel::consoleFilter() const { return m_consoleFilter; }

void LibraryFilterModel::setConsoleFilter(const QString& value) {
  const QString normalized = ConsoleCatalog::idFor(value.trimmed());
  if (m_consoleFilter == normalized) {
    return;
  }
  m_consoleFilter = normalized;
  rebuildProxy();
  emit consoleNavigationChanged();
}

void LibraryFilterModel::rebuildProxy() {
  refreshLibrarySources();
  if (sourceModel() == nullptr) {
    return;
  }
  // Entering or leaving a console swaps more than a thousand rows at once.
  // beginFilterChange/endFilterChange would replay that as one insert or
  // remove per row and freeze the grid, so drop the mapping and let the proxy
  // rebuild it in one pass. This is a single layout change for the view, with
  // no detach from the source model in between.
  const bool hadConsoleCards = hasConsoleCards();
  recountSystems();
  emit metadataOptionsChanged();
  invalidate();
  if (m_sortMode == SortMode::Size) {
    if (auto* games = qobject_cast<UnifiedGameModel*>(sourceModel())) {
      games->requestAllDiskUsage();
    }
  }
  if (hadConsoleCards != hasConsoleCards())
    emit consoleNavigationChanged();
}

QString LibraryFilterModel::consoleTitle() const {
  return m_consoleFilter.isEmpty() ? QString{} : ConsoleCatalog::displayNameFor(m_consoleFilter);
}

QStringList LibraryFilterModel::tagNames() const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  return games == nullptr ? QStringList{} : games->tagNames();
}

QString LibraryFilterModel::searchText() const { return m_searchText; }

void LibraryFilterModel::setSearchText(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_searchText == normalized) {
    return;
  }

  updateSearchWords(normalized);
  beginFilterChange();
  recountSystems();
  endFilterChange(Direction::Rows);
  emit searchTextChanged();
}

void LibraryFilterModel::updateSearchWords(const QString& text) {
  m_searchText = text;
  static const QRegularExpression whitespace(QStringLiteral("\\s+"));
  m_searchWords.clear();
  QSet<QString> seen;
  for (const QString& part : text.split(whitespace, Qt::SkipEmptyParts)) {
    const QString spaced = searchForms(part).spaced;
    if (spaced.isEmpty() || seen.contains(spaced))
      continue;
    seen.insert(spaced);
    SearchWord word{spaced, {}};
    if (spaced.contains(QLatin1Char(' '))) {
      word.joined.remove(QLatin1Char(' '));
      word.pieces = spaced.split(QLatin1Char(' '));
    }
    m_searchWords.append(std::move(word));
  }
}

LibraryFilterModel::Mode LibraryFilterModel::mode() const { return m_mode; }

void LibraryFilterModel::setMode(Mode value) {
  if (m_mode == value) {
    return;
  }

  const bool reorder = (m_mode == Mode::Recent) != (value == Mode::Recent);
  m_mode = value;
  if (reorder) {
    // Entering or leaving Recent changes the order as well as the rows.
    setSortRole(activeSortRole());
    recountSystems();
    invalidate();
    sort(0);
  } else {
    beginFilterChange();
    recountSystems();
    endFilterChange(Direction::Rows);
  }
  refreshLibrarySources();
  emit modeChanged();
}

QVariantMap LibraryFilterModel::get(int row) const {
  if (row < 0 || row >= rowCount()) {
    return {};
  }

  QVariantMap result;
  const auto roles = sourceModel()->roleNames();
  for (auto iterator = roles.cbegin(); iterator != roles.cend(); ++iterator) {
    result.insert(QString::fromUtf8(iterator.value()), data(index(row, 0), iterator.key()));
  }
  return result;
}

int LibraryFilterModel::indexOf(const QString& source, const QString& runner,
                                const QString& appId) const {
  if (source.isEmpty() || appId.isEmpty()) {
    return -1;
  }
  const QString normalizedRunner = runner.isNull() ? QStringLiteral("") : runner;
  for (int row = 0; row < rowCount(); ++row) {
    const QModelIndex game = index(row, 0);
    if (game.data(GameRoles::AppId).toString() != appId ||
        game.data(GameRoles::Source).toString() != source) {
      if (game.data(GameRoles::Linked).toBool()) {
        for (const QVariant& value : installations(row)) {
          const QVariantMap installation = value.toMap();
          if (installation.value(QStringLiteral("source")).toString() == source &&
              installation.value(QStringLiteral("runner")).toString() == normalizedRunner &&
              installation.value(QStringLiteral("appId")).toString() == appId) return row;
        }
      }
      continue;
    }
    const QString gameRunner = game.data(GameRoles::Runner).toString();
    if ((gameRunner.isNull() ? QStringLiteral("") : gameRunner) == normalizedRunner) {
      return row;
    }
  }
  return -1;
}

void LibraryFilterModel::toggleFavorite(int row) {
  if (row < 0 || row >= rowCount()) {
    return;
  }

  QMetaObject::invokeMethod(sourceModel(), "toggleFavorite",
                            Q_ARG(int, mapToSource(index(row, 0)).row()));
}

void LibraryFilterModel::toggleHidden(int row) {
  if (row < 0 || row >= rowCount()) {
    return;
  }
  QMetaObject::invokeMethod(sourceModel(), "toggleHidden",
                            Q_ARG(int, mapToSource(index(row, 0)).row()));
}

bool LibraryFilterModel::setCustomCover(int row, const QUrl& sourceUrl) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return false;
  }
  return games->setCustomCover(mapToSource(index(row, 0)).row(), sourceUrl);
}

bool LibraryFilterModel::resetCustomCover(int row) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return false;
  }
  return games->resetCustomCover(mapToSource(index(row, 0)).row());
}

bool LibraryFilterModel::setCustomArtwork(int row, const QString& kind, const QUrl& sourceUrl) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games && row >= 0 && row < rowCount() &&
         games->setCustomArtwork(mapToSource(index(row, 0)).row(), kind, sourceUrl);
}
bool LibraryFilterModel::resetCustomArtwork(int row, const QString& kind) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games && row >= 0 && row < rowCount() &&
         games->resetCustomArtwork(mapToSource(index(row, 0)).row(), kind);
}

QVariantList LibraryFilterModel::installations(int row) const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return {};
  }
  return games->installations(mapToSource(index(row, 0)).row());
}

QVariantMap LibraryFilterModel::preferredInstallation(int row) const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount()
             ? games->preferredInstallation(mapToSource(index(row, 0)).row())
             : QVariantMap{};
}

bool LibraryFilterModel::setPreferredInstallation(int row, const QString& source,
                                                  const QString& runner, const QString& appId) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount() &&
         games->setPreferredInstallation(mapToSource(index(row, 0)).row(), source, runner, appId);
}

QVariantList LibraryFilterModel::linkCandidates(int row, const QString& search) const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return {};
  }
  return games->linkCandidates(mapToSource(index(row, 0)).row(), search);
}

bool LibraryFilterModel::linkGames(int row, const QString& source, const QString& runner,
                                   const QString& appId) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return false;
  }
  return games->linkGames(mapToSource(index(row, 0)).row(), source, runner, appId);
}

bool LibraryFilterModel::recordLaunch(int row, const QString& source, const QString& runner,
                                      const QString& appId) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return false;
  }
  return games->recordLaunch(mapToSource(index(row, 0)).row(), source, runner, appId);
}

bool LibraryFilterModel::recordLaunchByIdentity(const QString& source, const QString& runner,
                                                const QString& appId) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (!games) return false;
  // Resolve against the full library, including linked installations, even if
  // the user changed filters while the launcher was opening.
  int row = -1;
  if (PlayRequest::findInstallation(*games, LaunchKey{source, runner, appId}, &row).isEmpty())
    return false;
  return games->recordLaunch(row, source, runner, appId);
}

bool LibraryFilterModel::unlinkGames(int row) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games == nullptr || row < 0 || row >= rowCount()) {
    return false;
  }
  return games->unlinkGames(mapToSource(index(row, 0)).row());
}

bool LibraryFilterModel::setCompletionStatus(int row, const QString& status) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount() &&
         games->setCompletionStatus(mapToSource(index(row, 0)).row(), status);
}

bool LibraryFilterModel::setTags(int row, const QString& tags) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount() &&
         games->setTags(mapToSource(index(row, 0)).row(), tags);
}

QString LibraryFilterModel::gameNote(int row) const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount()
             ? games->gameNote(mapToSource(index(row, 0)).row())
             : QString{};
}

bool LibraryFilterModel::setGameNote(int row, const QString& note) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount() &&
         games->setGameNote(mapToSource(index(row, 0)).row(), note);
}

void LibraryFilterModel::requestDiskUsage(int row) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games != nullptr && row >= 0 && row < rowCount()) {
    games->requestDiskUsage(mapToSource(index(row, 0)).row());
  }
}

bool LibraryFilterModel::openInstallFolder(const QString& path) const {
  const auto* games = qobject_cast<const UnifiedGameModel*>(sourceModel());
  return games != nullptr && games->openInstallFolder(path);
}

bool LibraryFilterModel::createCollection(const QString& name) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && games->createCollection(name);
}

bool LibraryFilterModel::deleteCollection(const QString& name) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  if (games == nullptr || !games->deleteCollection(name)) {
    return false;
  }
  if (m_collectionFilter.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
    setCollectionFilter({});
  }
  return true;
}

bool LibraryFilterModel::setCollectionMembership(int row, const QString& name, bool included) {
  auto* games = qobject_cast<UnifiedGameModel*>(sourceModel());
  return games != nullptr && row >= 0 && row < rowCount() &&
         games->setCollectionMembership(mapToSource(index(row, 0)).row(), name, included);
}

bool LibraryFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
  const QModelIndex sourceIndex = sourceModel()->index(sourceRow, 0, sourceParent);

  const bool isPortal = sourceIndex.data(GameRoles::IsPortal).toBool();
  const QString system = ConsoleCatalog::idFor(sourceIndex.data(GameRoles::System).toString());
  // A system is either spread across the library as tiles or kept behind a
  // console card. Pinned games stay in the library either way, and the expand
  // toggle opens every following system, regardless of collection size.
  const bool cardGame = !isPortal && !system.isEmpty() && m_cardSystems.contains(system) && m_portalSystems.contains(system);
  if (m_consolePortalsEnabled) {
    if (m_consoleFilter.isEmpty()) {
      // A search is for games, so it looks inside every console and lists the games it
      // finds, instead of answering with the console cards they sit behind.
      const bool expanded = !m_searchText.isEmpty() || systemExpanded(system);
      if (isPortal && expanded) {
        return false;
      }
      if (cardGame && !expanded && !sourceIndex.data(GameRoles::Pinned).toBool()) {
        return false;
      }
    } else if (isPortal || system != m_consoleFilter) {
      return false;
    }
  } else if (isPortal) {
    return false;
  }

  if (isPortal) return m_filteredSystemCounts.value(system) > 0;
  return matchesGameFilters(sourceIndex);
}

bool LibraryFilterModel::matchesGameFilters(const QModelIndex& sourceIndex) const {
  if (!m_reviewFilter.isEmpty()) {
    const auto* unified = qobject_cast<const UnifiedGameModel*>(sourceModel());
    auto reasons = unified ? unified->reviewReasons(sourceIndex.row()) : QStringList{};
    if (!unified) {
      if (sourceIndex.data(GameRoles::NeedsIdentification).toBool()) reasons << "identification";
      if (sourceIndex.data(GameRoles::CoverPath).toString().isEmpty()) reasons << "artwork";
      if (sourceIndex.data(GameRoles::Installed).isValid() &&
          !sourceIndex.data(GameRoles::Installed).toBool() &&
          sourceIndex.data(GameRoles::Source).toString() != "Steam" &&
          sourceIndex.data(GameRoles::Source).toString() != "Heroic")
        reasons << "missing-file";
    }
    if (!ReviewAvailability::matchesFilter(m_reviewFilter, reasons)) return false;
  }
  const QString primarySource = sourceIndex.data(GameRoles::Source).toString();
  const bool installed = gameIsInstalled(sourceIndex);
  if ((m_availability == Availability::Installed && !installed) ||
      (m_availability == Availability::ReadyToInstall && installed)) {
    return false;
  }

  if (!m_sourceFilters.isEmpty()) {
    const QStringList linkedSources =
        sourceIndex.data(GameRoles::LinkedSources).toString().split(QStringLiteral(" + "));
    if (!sourceSelected(primarySource) &&
        std::none_of(linkedSources.cbegin(), linkedSources.cend(),
                     [this](const QString& source) { return sourceSelected(source); })) {
      return false;
    }
  }

  const bool hidden = sourceIndex.data(GameRoles::Hidden).toBool();
  if (m_mode == Mode::Hidden && !hidden) {
    return false;
  }
  if (m_mode != Mode::Hidden && !m_showHidden && hidden) {
    return false;
  }

  if (m_mode == Mode::Favorites && !sourceIndex.data(GameRoles::Favorite).toBool()) {
    return false;
  }
  if (m_mode == Mode::Recent) {
    const qint64 lastPlayed = sourceIndex.data(GameRoles::LastPlayed).toLongLong();
    if (lastPlayed <= 0 || lastPlayed < m_recentCutoff)
      return false;
  }

  if (!m_completionFilter.isEmpty() &&
      sourceIndex.data(GameRoles::CompletionStatus).toString() != m_completionFilter) {
    return false;
  }
  const auto containsCaseInsensitive = [](const QStringList& values, const QString& expected) {
    return std::any_of(values.cbegin(), values.cend(), [&expected](const QString& value) {
      return value.compare(expected, Qt::CaseInsensitive) == 0;
    });
  };
  if (!m_collectionFilter.isEmpty() &&
      !containsCaseInsensitive(sourceIndex.data(GameRoles::Collections).toStringList(),
                               m_collectionFilter)) {
    return false;
  }
  if (!m_tagFilter.isEmpty() &&
      !containsCaseInsensitive(sourceIndex.data(GameRoles::Tags).toStringList(), m_tagFilter)) {
    return false;
  }

  if (!m_genreFilter.isEmpty() &&
      !containsCaseInsensitive(sourceIndex.data(GameRoles::Genres).toStringList(), m_genreFilter))
    return false;
  if (!m_decadeFilter.isEmpty()) {
    const int year = sourceIndex.data(GameRoles::Year).toInt();
    if (year <= 0 || QString::number(year / 10 * 10) + "s" != m_decadeFilter)
      return false;
  }
  if (!m_platformFilter.isEmpty() && platformFor(sourceIndex) != m_platformFilter)
    return false;

  if (m_searchText.isEmpty()) {
    return true;
  }

  // A query of punctuation alone has no words, so it is looked for as typed.
  if (m_searchWords.isEmpty()) {
    return sourceIndex.data(GameRoles::Title).toString().contains(m_searchText, Qt::CaseInsensitive) ||
           sourceIndex.data(GameRoles::Subtitle).toString().contains(m_searchText, Qt::CaseInsensitive) ||
           sourceIndex.data(GameRoles::Tags).toStringList().join(QLatin1Char(' '))
               .contains(m_searchText, Qt::CaseInsensitive);
  }

  if (m_searchCache.size() != sourceModel()->rowCount())
    m_searchCache.resize(sourceModel()->rowCount());
  auto& cached = m_searchCache[sourceIndex.row()];
  if (!cached) {
    cached = searchForms(sourceIndex.data(GameRoles::Title).toString() + QLatin1Char(' ') +
                         sourceIndex.data(GameRoles::Subtitle).toString() + QLatin1Char(' ') +
                         sourceIndex.data(GameRoles::Tags).toStringList().join(QLatin1Char(' ')));
  }
  const auto found = [&cached](const QString& text) {
    return cached->joined.contains(text) || cached->spaced.contains(text);
  };
  return std::all_of(m_searchWords.cbegin(), m_searchWords.cend(), [&found](const SearchWord& word) {
    return found(word.joined) ||
           (!word.pieces.isEmpty() && std::all_of(word.pieces.cbegin(), word.pieces.cend(), found));
  });
}

bool LibraryFilterModel::lessThan(const QModelIndex& left, const QModelIndex& right) const {
  if (m_mode == Mode::Recent) {
    const qint64 leftPlayed = left.data(GameRoles::LastPlayed).toLongLong();
    const qint64 rightPlayed = right.data(GameRoles::LastPlayed).toLongLong();
    if (leftPlayed != rightPlayed) return leftPlayed > rightPlayed;
  }
  if (m_sortMode == SortMode::Size) {
    const qint64 leftBytes = left.data(GameRoles::InstallBytes).isValid()
                                 ? left.data(GameRoles::InstallBytes).toLongLong()
                                 : -1;
    const qint64 rightBytes = right.data(GameRoles::InstallBytes).isValid()
                                  ? right.data(GameRoles::InstallBytes).toLongLong()
                                  : -1;
    if (leftBytes != rightBytes) {
      return leftBytes > rightBytes;
    }
  }
  if (m_sortMode == SortMode::Installed) {
    const bool leftInstalled = gameIsInstalled(left);
    const bool rightInstalled = gameIsInstalled(right);
    if (leftInstalled != rightInstalled) return leftInstalled;
  }
  if (m_sortMode == SortMode::Popularity) {
    const double a = left.data(GameRoles::Popularity).isValid() ? left.data(GameRoles::Popularity).toDouble() : -1;
    const double b = right.data(GameRoles::Popularity).isValid() ? right.data(GameRoles::Popularity).toDouble() : -1;
    if (a != b) return a > b;
  }
  if (m_sortMode == SortMode::Rating) {
    const int a = left.data(GameRoles::Rating).isValid() ? left.data(GameRoles::Rating).toInt() : -1;
    const int b = right.data(GameRoles::Rating).isValid() ? right.data(GameRoles::Rating).toInt() : -1;
    if (a != b) return a > b;
  }
  if (m_sortMode == SortMode::RecentlyPlayed) {
    const qint64 leftPlayed = left.data(GameRoles::LastPlayed).toLongLong();
    const qint64 rightPlayed = right.data(GameRoles::LastPlayed).toLongLong();
    if (leftPlayed != rightPlayed) {
      return leftPlayed > rightPlayed;
    }
  }
  if (m_sortMode == SortMode::Playtime) {
    const qint64 leftHours = left.data(GameRoles::PlaytimeSeconds).toLongLong();
    const qint64 rightHours = right.data(GameRoles::PlaytimeSeconds).toLongLong();
    if (leftHours != rightHours) {
      return leftHours > rightHours;
    }
  }
  const int titleOrder = left.data(GameRoles::Title).toString().localeAwareCompare(right.data(GameRoles::Title).toString());
  if (titleOrder != 0) return titleOrder < 0;
  return left.data(GameRoles::MetadataKey).toString() < right.data(GameRoles::MetadataKey).toString();
}
