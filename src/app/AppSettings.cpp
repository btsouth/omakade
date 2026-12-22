#include "app/AppSettings.h"
#include "ask/AskAgent.h"
#include "guide/GuideClient.h"
#include "guide/GuidePlugin.h"

#include <QCoreApplication>
#include <QtConcurrent>
#include "launch/GamingTools.h"

#include "highlights/HighlightSettings.h"
#include "highlights/ReplayBuffer.h"
#include "backup/BackupArchive.h"
#include <QDateTime>

#include "library/ConsoleCatalog.h"
#include "tracking/PrivateStorage.h"
#include "tracking/SessionDatabase.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThread>
#include <QUuid>
#include <QUrl>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace {
QString normalizedLibraryPath(QString path) {
  if (path.startsWith(QStringLiteral("file:"))) {
    const QUrl url(path);
    if (!url.isLocalFile() || !url.host().isEmpty()) return {};
    path = url.toLocalFile();
  }
  if (path.startsWith(QStringLiteral("~/"))) path = QDir::homePath() + path.mid(1);
  if (!QDir::isAbsolutePath(path) || path.size() > 4096) return {};
  for (QChar c : path) {
    if (c.category() == QChar::Other_Control) return {};
  }
  return QDir::cleanPath(path);
}
QString normalizedRommUrl(const QString& value) {
  QUrl url(value.trimmed(), QUrl::StrictMode);
  const QString scheme = url.scheme().toLower();
  if (!url.isValid() || (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) ||
      url.host().isEmpty() || !url.userName().isEmpty() || !url.password().isEmpty() ||
      !url.query().isEmpty() || !url.fragment().isEmpty()) {
    return {};
  }
  QString path = url.path();
  while (path.size() > 1 && path.endsWith(QLatin1Char('/')))
    path.chop(1);
  if (path == QStringLiteral("/"))
    path.clear();
  url.setPath(path);
  return url.toString(QUrl::FullyEncoded);
}
}

QStringList AppSettings::gogLibraryPaths() const { return m_gogLibraryPaths; }

bool AppSettings::addGogLibraryPath(const QString& value) {
  const QString path = normalizedLibraryPath(value);
  if (path.isEmpty() || m_gogLibraryPaths.size() >= 64) return false;
  if (m_gogLibraryPaths.contains(path)) return true;
  m_gogLibraryPaths.append(path);
  if (!save()) {
    m_gogLibraryPaths.removeLast();
    return false;
  }
  emit gogLibraryPathsChanged();
  return true;
}

bool AppSettings::removeGogLibraryPath(const QString& path) {
  const int index = m_gogLibraryPaths.indexOf(path);
  if (index < 0) return false;
  m_gogLibraryPaths.removeAt(index);
  if (!save()) {
    m_gogLibraryPaths.insert(index, path);
    return false;
  }
  emit gogLibraryPathsChanged();
  return true;
}

QString AppSettings::gogLibraryPathStatus(const QString& path) const {
  const QFileInfo directory(path);
  if (!directory.exists()) return QStringLiteral("Unavailable. Reconnect the drive to scan this folder.");
  if (!directory.isDir()) return QStringLiteral("This path is not a folder.");
  if (!QDir(path).isReadable()) return QStringLiteral("This folder cannot be read. Check its permissions.");
  return QStringLiteral("Available");
}

AppSettings::AppSettings(const QString& path, QObject* parent)
    : QObject(parent), m_path(path.isEmpty() ? defaultPath() : path) {
  load();
}

namespace {
// Keep this list and the QML sort cycle in step. New modes are appended so saved numeric IDs
// retain their meaning, and this list stays above backupSettings(), which maps the stored name.
const QStringList kSortModeNames = {QStringLiteral("title"), QStringLiteral("recent"),
                                    QStringLiteral("playtime"), QStringLiteral("rating"),
                                    QStringLiteral("popularity"), QStringLiteral("installed"),
                                    QStringLiteral("size")};
const QStringList kMotionPreferences = {QStringLiteral("system"), QStringLiteral("reduced"),
                                        QStringLiteral("full")};
bool validTextSizePreference(int value) {
  return value == 0 || AppSettings::textSizes().contains(value);
}
}  // namespace

QJsonObject AppSettings::backupSettings() const {
  QJsonObject settings{{"kyty_enabled", m_kytyEnabled},
          {"kyty_auto", m_kytyAuto},
          {"native_ports_enabled", m_nativePortsEnabled},
          {"native_ports_auto", m_nativePortsAuto},
          {"game_vibes_enabled", m_gameVibesEnabled},
          {"game_vibes_auto", m_gameVibesAuto},
          {"minecraft_enabled", m_minecraftEnabled},
          {"minecraft_auto", m_minecraftAuto},
          {"geforcenow_enabled", m_geforceNowEnabled},
          {"geforcenow_auto", m_geforceNowAuto},
          {"xboxcloud_enabled", m_xboxCloudEnabled},
          {"xboxcloud_auto", m_xboxCloudAuto},
          {"bottles_enabled", m_bottlesEnabled},
          {"bottles_auto", m_bottlesAuto},
          {"itch_enabled", m_itchEnabled},
          {"itch_auto", m_itchAuto},
          {"scummvm_enabled", m_scummvmEnabled},
          {"scummvm_auto", m_scummvmAuto},
          {"shadps4_enabled", m_shadps4Enabled},
          {"cemu_enabled", m_cemuEnabled},
          {"melonds_enabled", m_melondsEnabled},
          {"dolphin_enabled", m_dolphinEnabled},
          {"shadps4_auto", m_shadps4Auto},
          {"cemu_auto", m_cemuAuto},
          {"melonds_auto", m_melondsAuto},
          {"dolphin_auto", m_dolphinAuto},
          {"console_portals_enabled", m_consolePortalsEnabled},
          {"expand_consoles", m_expandConsoles},
          {"prefer_standalone_emulators", m_preferStandaloneEmulators},
          {"track_play_sessions", m_trackPlaySessions},
          {"pause_unfocused_sessions", m_pauseUnfocusedSessions},
          {"discord_presence", m_discordPresence},
          {"stats_period", m_statsPeriod},
          {"cover_size", m_coverSize},
          {"couch_cover_size", m_couchCoverSize},
          {"console_expand_limit", m_consoleExpandLimit},
          {"rom_folders", QJsonArray::fromStringList(m_romFolders)},
          {"console_layouts", QJsonArray::fromStringList(m_consoleLayouts)},
          {"reduced_motion", m_motionPreference == QStringLiteral("reduced")},
          {"motion", m_motionPreference},
          {"text_size", m_textSizePreference},
          {"artwork_cache_limit_mb", m_artworkCacheLimitMb},
          {"steam_enabled", m_steamEnabled},
          {"lutris_enabled", m_lutrisEnabled},
          {"heroic_enabled", m_heroicEnabled},
          {"gog_enabled", m_gogEnabled},
          {"faugus_enabled", m_faugusEnabled},
          {"xodus_enabled", m_xodusEnabled},
          {"epic_enabled", m_epicEnabled},
          {"retroarch_enabled", m_retroArchEnabled},
          {"rpcs3_enabled", m_rpcs3Enabled},
          {"ppsspp_enabled", m_ppssppEnabled},
          {"pcsx2_enabled", m_pcsx2Enabled},
          {"ryujinx_enabled", m_ryujinxEnabled},
          {"pcsx2_auto", m_pcsx2Auto},
          {"rpcs3_auto", m_rpcs3Auto},
          {"ppsspp_auto", m_ppssppAuto},
          {"ryujinx_auto", m_ryujinxAuto},
          {"battlenet_enabled", m_battleNetEnabled},
          {"close_after_launch", m_closeAfterLaunch},
          {"couch_mode", m_couchModeEnabled},
          {"couch_library_view", m_couchLibraryView},
          {"library_sort_mode", kSortModeNames.value(m_librarySortMode)},
          {"gog_library_paths", QJsonArray::fromStringList(m_gogLibraryPaths)}};
  // Written only when on: an older release refuses a setting it does not know, and these
  // are off unless chosen.
  if (m_gameModeByDefault) settings.insert("gamemode_by_default", true);
  if (m_mangoHudOverlayByDefault) settings.insert("mangohud_overlay_by_default", true);
  return settings;
}

void AppSettings::assignBackupSettings(const QJsonObject& settings) {
  m_kytyEnabled = settings.value("kyty_enabled").toBool();
  m_kytyAuto = settings.value("kyty_auto").toBool();
  m_nativePortsEnabled = settings.value("native_ports_enabled").toBool();
  m_nativePortsAuto = settings.value("native_ports_auto").toBool();
  m_gameVibesEnabled = settings.value("game_vibes_enabled").toBool();
  m_gameVibesAuto = settings.value("game_vibes_auto").toBool();
  m_minecraftEnabled = settings.value("minecraft_enabled").toBool();
  m_minecraftAuto = settings.value("minecraft_auto").toBool();
  m_geforceNowEnabled = settings.value("geforcenow_enabled").toBool();
  m_geforceNowAuto = settings.value("geforcenow_auto").toBool();
  m_xboxCloudEnabled = settings.value("xboxcloud_enabled").toBool();
  m_xboxCloudAuto = settings.value("xboxcloud_auto").toBool();
  m_bottlesEnabled = settings.value("bottles_enabled").toBool();
  m_bottlesAuto = settings.value("bottles_auto").toBool();
  m_itchEnabled = settings.value("itch_enabled").toBool();
  m_itchAuto = settings.value("itch_auto").toBool();
  m_scummvmEnabled = settings.value("scummvm_enabled").toBool();
  m_scummvmAuto = settings.value("scummvm_auto").toBool();
  m_shadps4Enabled = settings.value("shadps4_enabled").toBool();
  m_cemuEnabled = settings.value("cemu_enabled").toBool();
  m_melondsEnabled = settings.value("melonds_enabled").toBool();
  m_dolphinEnabled = settings.value("dolphin_enabled").toBool();
  m_shadps4Auto = settings.value("shadps4_auto").toBool();
  m_cemuAuto = settings.value("cemu_auto").toBool();
  m_melondsAuto = settings.value("melonds_auto").toBool();
  m_dolphinAuto = settings.value("dolphin_auto").toBool();
  m_consolePortalsEnabled = settings.value("console_portals_enabled").toBool();
  m_expandConsoles = settings.value("expand_consoles").toBool();
  m_preferStandaloneEmulators = settings.value("prefer_standalone_emulators").toBool();
  m_gameModeByDefault = settings.value("gamemode_by_default").toBool();
  m_mangoHudOverlayByDefault = settings.value("mangohud_overlay_by_default").toBool();
  m_trackPlaySessions = settings.value("track_play_sessions").toBool();
  m_pauseUnfocusedSessions = settings.value("pause_unfocused_sessions").toBool();
  m_discordPresence = settings.value("discord_presence").toBool();
  m_coverSize = settings.value("cover_size").toInt();
  m_couchCoverSize = settings.value("couch_cover_size").toInt();
  m_consoleExpandLimit = settings.value("console_expand_limit").toInt();
  m_romFolders.clear();
  for (const auto& value : settings.value("rom_folders").toArray())
    m_romFolders.append(value.toString());
  m_consoleLayouts.clear();
  for (const auto& value : settings.value("console_layouts").toArray())
    m_consoleLayouts.append(value.toString());

  // Before "motion" existed, false only meant the default, which now follows the system.
  const QString motion = settings.value("motion").toString();
  m_motionPreference = kMotionPreferences.contains(motion) ? motion
                       : settings.value("reduced_motion").toBool() ? QStringLiteral("reduced")
                                                                  : QStringLiteral("system");
  const int textSize = settings.value("text_size").toInt();
  m_textSizePreference = validTextSizePreference(textSize) ? textSize : 0;
  m_artworkCacheLimitMb = settings.value("artwork_cache_limit_mb").toInt();
  m_steamEnabled = settings.value("steam_enabled").toBool();
  m_lutrisEnabled = settings.value("lutris_enabled").toBool();
  m_heroicEnabled = settings.value("heroic_enabled").toBool();
  m_gogEnabled = settings.value("gog_enabled").toBool();
  m_faugusEnabled = settings.value("faugus_enabled").toBool();
  m_xodusEnabled = settings.value("xodus_enabled").toBool();
  m_epicEnabled = settings.value("epic_enabled").toBool();
  m_retroArchEnabled = settings.value("retroarch_enabled").toBool();
  m_rpcs3Enabled = settings.value("rpcs3_enabled").toBool();
  m_ppssppEnabled = settings.value("ppsspp_enabled").toBool();
  m_pcsx2Enabled = settings.value("pcsx2_enabled").toBool();
  m_ryujinxEnabled = settings.value("ryujinx_enabled").toBool();
  m_pcsx2Auto = settings.value("pcsx2_auto").toBool();
  m_rpcs3Auto = settings.value("rpcs3_auto").toBool();
  m_ppssppAuto = settings.value("ppsspp_auto").toBool();
  m_ryujinxAuto = settings.value("ryujinx_auto").toBool();
  m_battleNetEnabled = settings.value("battlenet_enabled").toBool();
  m_closeAfterLaunch = settings.value("close_after_launch").toBool();
  m_couchModeEnabled = settings.value("couch_mode").toBool();
  m_statsPeriod = settings.value("stats_period").toString() == "all" ? "all" : "year";
  m_couchLibraryView = settings.value("couch_library_view").toString();
  m_librarySortMode =
      qMax(0, static_cast<int>(kSortModeNames.indexOf(settings.value("library_sort_mode").toString())));
  m_gogLibraryPaths.clear();
  for (const auto& path : settings.value("gog_library_paths").toArray()) {
    const QString normalized = normalizedLibraryPath(path.toString());
    if (!normalized.isEmpty() && !m_gogLibraryPaths.contains(normalized)) m_gogLibraryPaths.append(normalized);
  }
}

bool AppSettings::applyBackupSettings(const QJsonObject& settings, bool replace) {
  BackupPayload check;
  check.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
  check.settings = settings;
  if (!BackupArchive::validate(check)) return false;
  const auto before = backupSettings();
  AppSettings defaults(UnloadedSettings{});
  auto merged = replace ? defaults.backupSettings() : before;
  // Archives written before these settings existed have no opinion about them.
  for (const auto& key :
       QStringList{"kyty_enabled", "kyty_auto", "native_ports_enabled", "native_ports_auto",
                   "game_vibes_enabled", "game_vibes_auto",
                   "minecraft_enabled", "minecraft_auto",
                   "geforcenow_enabled", "geforcenow_auto",
                   "xboxcloud_enabled", "xboxcloud_auto",
                   "bottles_enabled", "bottles_auto",
                   "itch_enabled", "itch_auto",
                   "scummvm_enabled", "scummvm_auto",
                   "shadps4_enabled", "cemu_enabled", "melonds_enabled", "rpcs3_enabled",
                   "ppsspp_enabled", "dolphin_enabled", "shadps4_auto", "cemu_auto",
                   "melonds_auto", "rpcs3_auto", "ppsspp_auto", "dolphin_auto",
                   "console_portals_enabled", "expand_consoles",
                   "prefer_standalone_emulators", "track_play_sessions", "cover_size",
                   "couch_cover_size", "console_expand_limit", "rom_folders", "console_layouts",
                   "pause_unfocused_sessions", "discord_presence", "stats_period",
                   "xodus_enabled", "epic_enabled", "text_size", "gamemode_by_default",
                   "mangohud_overlay_by_default"})
    if (!settings.contains(key))
      merged.insert(key, before.value(key));
  for (auto value = settings.begin(); value != settings.end(); ++value) merged.insert(value.key(), value.value());
  // A legacy reduced_motion without motion decides the preference on its own.
  if (!settings.contains("motion") && settings.contains("reduced_motion")) merged.remove("motion");
  assignBackupSettings(merged);
  if (!save()) { assignBackupSettings(before); return false; }
  emit reducedMotionChanged(); emit textSizeChanged(); emit artworkCacheLimitMbChanged();
  emit sourcesChanged();
  emit closeAfterLaunchChanged(); emit couchModeEnabledChanged(); emit couchLibraryViewChanged();
  emit statsPeriodChanged();
  emit librarySortModeChanged(); emit gogLibraryPathsChanged();
  emit consolePortalsEnabledChanged();
  emit expandConsolesChanged();
  emit preferStandaloneEmulatorsChanged();
  emit gamingToolsChanged();
  emit trackPlaySessionsChanged();
  emit pauseUnfocusedSessionsChanged();
  emit discordPresenceChanged();
  emit coverSizeChanged();
  emit couchCoverSizeChanged();
  emit consoleExpandLimitChanged();
  emit romFoldersChanged();
  emit consoleLayoutsChanged();
  return true;
}

void AppSettings::setProtonDbEnabled(bool value) {
  if (m_protonDbEnabled == value) return;
  const bool previous = m_protonDbEnabled;
  m_protonDbEnabled = value;
  if (!save()) { m_protonDbEnabled = previous; return; }
  emit protonDbEnabledChanged();
}

void AppSettings::setProtonDbBadges(bool value) {
  if (m_protonDbBadges == value) return;
  const bool previous = m_protonDbBadges;
  m_protonDbBadges = value;
  if (!save()) { m_protonDbBadges = previous; return; }
  emit protonDbBadgesChanged();
}

void AppSettings::setMetadataAutoIdentify(bool value) {
  if (m_metadataAutoIdentify == value) return;
  const bool previous = m_metadataAutoIdentify;
  m_metadataAutoIdentify = value;
  if (!save()) { m_metadataAutoIdentify = previous; return; }
  emit metadataAutoIdentifyChanged();
}

bool AppSettings::reducedMotion() const {
  return m_motionPreference == QStringLiteral("reduced") ||
         (m_motionPreference == QStringLiteral("system") && m_systemReducedMotion);
}

void AppSettings::setReducedMotion(bool value) {
  setMotionPreference(value ? QStringLiteral("reduced") : QStringLiteral("full"));
}

void AppSettings::setMotionPreference(const QString& value) {
  if (!kMotionPreferences.contains(value) || m_motionPreference == value) {
    return;
  }
  m_motionPreference = value;
  save();
  emit reducedMotionChanged();
}

void AppSettings::setSystemReducedMotion(bool value) {
  if (m_systemReducedMotion == value) {
    return;
  }
  m_systemReducedMotion = value;
  emit reducedMotionChanged();
}

bool AppSettings::hyprlandAnimationsDisabled(const QByteArray& json) {
  const QJsonObject option = QJsonDocument::fromJson(json).object();
  if (option.contains(QStringLiteral("int"))) {
    return option.value(QStringLiteral("int")).toInt(1) == 0;
  }
  return option.value(QStringLiteral("bool")).toBool(true) == false;
}

bool AppSettings::gtkAnimationsDisabled(const QByteArray& output) {
  return output.trimmed() == "false";
}

void AppSettings::detectSystemReducedMotion() {
  const auto ask = [this](const QString& program, const QStringList& arguments,
                          bool (*disabled)(const QByteArray&)) {
    const QString executable = QStandardPaths::findExecutable(program);
    if (executable.isEmpty()) {
      return;
    }
    auto* process = new QProcess(this);
    connect(process, &QProcess::finished, this,
            [this, process, disabled](int exitCode, QProcess::ExitStatus status) {
              process->deleteLater();
              if (status == QProcess::NormalExit && exitCode == 0 &&
                  disabled(process->readAllStandardOutput())) {
                setSystemReducedMotion(true);
              }
            });
    connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
    process->start(executable, arguments);
  };
  if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
    ask(QStringLiteral("hyprctl"),
        {QStringLiteral("getoption"), QStringLiteral("animations:enabled"), QStringLiteral("-j")},
        &hyprlandAnimationsDisabled);
  }
  ask(QStringLiteral("gsettings"),
      {QStringLiteral("get"), QStringLiteral("org.gnome.desktop.interface"),
       QStringLiteral("enable-animations")},
      &gtkAnimationsDisabled);
}

QList<int> AppSettings::textSizes() { return {90, 100, 115, 130, 150}; }

void AppSettings::setTextSizePreference(int value) {
  if (!validTextSizePreference(value) || m_textSizePreference == value) {
    return;
  }
  m_textSizePreference = value;
  save();
  emit textSizeChanged();
}

void AppSettings::setSystemTextSize(int value) {
  if (!textSizes().contains(value) || m_systemTextSize == value) {
    return;
  }
  m_systemTextSize = value;
  emit textSizeChanged();
}

int AppSettings::textSize() const {
  return m_textSizePreference == 0 ? m_systemTextSize : m_textSizePreference;
}

int AppSettings::nearestTextSize(double factor) {
  int nearest = 100;
  for (const int size : textSizes()) {
    if (qAbs(size - factor * 100) < qAbs(nearest - factor * 100)) nearest = size;
  }
  return nearest;
}

int AppSettings::gtkTextSize(const QByteArray& output) {
  bool valid = false;
  const double factor = output.trimmed().toDouble(&valid);
  return valid && factor >= 0.5 && factor <= 4 ? nearestTextSize(factor) : 0;
}

void AppSettings::detectSystemTextSize() {
  const QString executable = QStandardPaths::findExecutable(QStringLiteral("gsettings"));
  if (executable.isEmpty()) {
    return;
  }
  auto* process = new QProcess(this);
  connect(process, &QProcess::finished, this,
          [this, process](int exitCode, QProcess::ExitStatus status) {
            process->deleteLater();
            const int size = gtkTextSize(process->readAllStandardOutput());
            if (status == QProcess::NormalExit && exitCode == 0 && size > 0) {
              setSystemTextSize(size);
            }
          });
  connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
  process->start(executable, {QStringLiteral("get"), QStringLiteral("org.gnome.desktop.interface"),
                              QStringLiteral("text-scaling-factor")});
}

int AppSettings::artworkCacheLimitMb() const { return m_artworkCacheLimitMb; }

void AppSettings::setArtworkCacheLimitMb(int value) {
  value = qBound(128, value, 8192);
  if (m_artworkCacheLimitMb == value) {
    return;
  }
  m_artworkCacheLimitMb = value;
  save();
  emit artworkCacheLimitMbChanged();
}

QString AppSettings::steamId() const { return m_steamId; }

void AppSettings::setSteamId(const QString& value) {
  static const QRegularExpression valid(QStringLiteral("^7656119[0-9]{10}$"));
  const QString normalized = value.trimmed();
  if ((!normalized.isEmpty() && !valid.match(normalized).hasMatch()) || m_steamId == normalized) {
    return;
  }
  m_steamId = normalized;
  save();
  emit steamIdChanged();
}

QString AppSettings::igdbClientId() const { return m_igdbClientId; }

void AppSettings::setIgdbClientId(const QString& value) {
  static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9]{5,64}$"));
  const QString normalized = value.trimmed();
  if ((!normalized.isEmpty() && !valid.match(normalized).hasMatch()) ||
      m_igdbClientId == normalized) {
    return;
  }
  m_igdbClientId = normalized;
  save();
  emit igdbClientIdChanged();
}

QString AppSettings::retroAchievementsUsername() const { return m_retroAchievementsUsername; }

void AppSettings::setRetroAchievementsUsername(const QString& value) {
  static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_-]{2,20}$"));
  const QString normalized = value.trimmed();
  if ((!normalized.isEmpty() && !valid.match(normalized).hasMatch()) ||
      m_retroAchievementsUsername == normalized) {
    return;
  }
  m_retroAchievementsUsername = normalized;
  save();
  emit retroAchievementsUsernameChanged();
}

void AppSettings::setEpicAccount(const QString& accountId, const QString& displayName) {
  static const QRegularExpression valid(QStringLiteral("^[0-9a-f]{32}$"));
  const QString id = valid.match(accountId).hasMatch() ? accountId : QString{};
  // A display name is the player's own text: one line, kept short.
  QString name = id.isEmpty() ? QString{} : displayName.simplified().left(64);
  if (m_epicAccountId == id && m_epicDisplayName == name) return;
  m_epicAccountId = id;
  m_epicDisplayName = name;
  save();
  emit epicAccountChanged();
}

bool AppSettings::steamEnabled() const { return m_steamEnabled; }

void AppSettings::setSteamEnabled(bool value) {
  if (m_steamEnabled == value) {
    return;
  }
  m_steamEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::lutrisEnabled() const { return m_lutrisEnabled; }

void AppSettings::setLutrisEnabled(bool value) {
  if (m_lutrisEnabled == value) {
    return;
  }
  m_lutrisEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::heroicEnabled() const { return m_heroicEnabled; }

void AppSettings::setHeroicEnabled(bool value) {
  if (m_heroicEnabled == value) {
    return;
  }
  m_heroicEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::gogEnabled() const { return m_gogEnabled; }

void AppSettings::setGogEnabled(bool value) {
  if (m_gogEnabled == value) {
    return;
  }
  m_gogEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::faugusEnabled() const { return m_faugusEnabled; }

void AppSettings::setFaugusEnabled(bool value) {
  if (m_faugusEnabled == value) {
    return;
  }
  m_faugusEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::retroArchEnabled() const { return m_retroArchEnabled; }

void AppSettings::setRetroArchEnabled(bool value) {
  if (m_retroArchEnabled == value) {
    return;
  }
  m_retroArchEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::pcsx2Enabled() const { return m_pcsx2Enabled; }

bool AppSettings::rpcs3Enabled() const { return m_rpcs3Enabled; }

bool AppSettings::ppssppEnabled() const { return m_ppssppEnabled; }

void AppSettings::setPpssppEnabled(bool value) {
  const bool wasAuto = m_ppssppAuto;
  m_ppssppAuto = false;
  if (m_ppssppEnabled == value && !wasAuto) {
    return;
  }
  m_ppssppEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setRpcs3Enabled(bool value) {
  const bool wasAuto = m_rpcs3Auto;
  m_rpcs3Auto = false;
  if (m_rpcs3Enabled == value && !wasAuto) {
    return;
  }
  m_rpcs3Enabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setPcsx2Enabled(bool value) {
  const bool wasAuto = m_pcsx2Auto;
  m_pcsx2Auto = false;  // an explicit user choice disables automatic detection
  if (m_pcsx2Enabled == value && !wasAuto) {
    return;
  }
  m_pcsx2Enabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::xodusEnabled() const { return m_xodusEnabled; }

void AppSettings::setXodusEnabled(bool value) {
  if (m_xodusEnabled == value) {
    return;
  }
  m_xodusEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::epicEnabled() const { return m_epicEnabled; }

void AppSettings::setEpicEnabled(bool value) {
  if (m_epicEnabled == value) {
    return;
  }
  m_epicEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::battleNetEnabled() const { return m_battleNetEnabled; }

void AppSettings::setBattleNetEnabled(bool value) {
  if (m_battleNetEnabled == value) {
    return;
  }
  m_battleNetEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setRommEnabled(bool value) {
  if (m_rommEnabled == value)
    return;
  const bool previous = m_rommEnabled;
  m_rommEnabled = value;
  if (!save()) {
    m_rommEnabled = previous;
    return;
  }
  emit sourcesChanged();
}

void AppSettings::setRommUrl(const QString& value) {
  const QString normalized = value.trimmed().isEmpty() ? QString{} : normalizedRommUrl(value);
  if ((!value.trimmed().isEmpty() && normalized.isEmpty()) || normalized == m_rommUrl)
    return;
  const QString previous = m_rommUrl;
  const QString previousApproval = m_rommHttpApprovedUrl;
  m_rommUrl = normalized;
  // A plain HTTP confirmation covers one server only.
  if (m_rommHttpApprovedUrl != normalized)
    m_rommHttpApprovedUrl.clear();
  if (!save()) {
    m_rommUrl = previous;
    m_rommHttpApprovedUrl = previousApproval;
    return;
  }
  emit rommConfigurationChanged();
}

void AppSettings::setRommHttpApproved(bool value) {
  const QString approved = value ? m_rommUrl : QString{};
  if (approved == m_rommHttpApprovedUrl)
    return;
  const QString previous = m_rommHttpApprovedUrl;
  m_rommHttpApprovedUrl = approved;
  if (!save()) {
    m_rommHttpApprovedUrl = previous;
    return;
  }
  emit rommConfigurationChanged();
}

void AppSettings::setRommLibraryRoot(const QString& value) {
  const QString normalized =
      value.trimmed().isEmpty() ? QString{} : normalizedLibraryPath(value);
  if ((!value.trimmed().isEmpty() && normalized.isEmpty()) || normalized == m_rommLibraryRoot)
    return;
  const QString previous = m_rommLibraryRoot;
  m_rommLibraryRoot = normalized;
  if (!save()) {
    m_rommLibraryRoot = previous;
    return;
  }
  emit rommConfigurationChanged();
}

bool AppSettings::ryujinxEnabled() const { return m_ryujinxEnabled; }

void AppSettings::setRyujinxEnabled(bool value) {
  const bool wasAuto = m_ryujinxAuto;
  m_ryujinxAuto = false;  // an explicit user choice disables automatic detection
  if (m_ryujinxEnabled == value && !wasAuto) {
    return;
  }
  m_ryujinxEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::pcsx2AutoEnabled() const { return m_pcsx2Auto; }

bool AppSettings::rpcs3AutoEnabled() const { return m_rpcs3Auto; }

bool AppSettings::ppssppAutoEnabled() const { return m_ppssppAuto; }

void AppSettings::setPpssppAutoEnabled(bool value) { m_ppssppAuto = value; }

void AppSettings::setRpcs3AutoEnabled(bool value) { m_rpcs3Auto = value; }

void AppSettings::setPcsx2AutoEnabled(bool value) { m_pcsx2Auto = value; }

bool AppSettings::ryujinxAutoEnabled() const { return m_ryujinxAuto; }

void AppSettings::setRyujinxAutoEnabled(bool value) { m_ryujinxAuto = value; }

bool AppSettings::shadps4Enabled() const { return m_shadps4Enabled; }

void AppSettings::setShadps4Enabled(bool value) {
  const bool wasAuto = m_shadps4Auto;
  m_shadps4Auto = false;
  if (m_shadps4Enabled == value && !wasAuto) {
    return;
  }
  m_shadps4Enabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::cemuEnabled() const { return m_cemuEnabled; }

void AppSettings::setCemuEnabled(bool value) {
  const bool wasAuto = m_cemuAuto;
  m_cemuAuto = false;
  if (m_cemuEnabled == value && !wasAuto) {
    return;
  }
  m_cemuEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::melondsEnabled() const { return m_melondsEnabled; }

void AppSettings::setMelondsEnabled(bool value) {
  const bool wasAuto = m_melondsAuto;
  m_melondsAuto = false;
  if (m_melondsEnabled == value && !wasAuto) {
    return;
  }
  m_melondsEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::xeniaEnabled() const { return m_xeniaEnabled; }

void AppSettings::setXeniaEnabled(bool value) {
  const bool wasAuto = m_xeniaAuto;
  m_xeniaAuto = false;
  if (m_xeniaEnabled == value && !wasAuto) {
    return;
  }
  m_xeniaEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setLichiiEnabled(bool value) {
  const bool wasAuto = m_lichiiAuto;
  m_lichiiAuto = false;
  if (m_lichiiEnabled == value && !wasAuto) {
    return;
  }
  m_lichiiEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setKytyEnabled(bool value) {
  const bool wasAuto = m_kytyAuto;
  m_kytyAuto = false;
  if (m_kytyEnabled == value && !wasAuto) {
    return;
  }
  m_kytyEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setGameVibesEnabled(bool value) {
  const bool wasAuto = m_gameVibesAuto;
  m_gameVibesAuto = false;
  if (m_gameVibesEnabled == value && !wasAuto) {
    return;
  }
  m_gameVibesEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setMinecraftEnabled(bool value) {
  const bool wasAuto = m_minecraftAuto;
  m_minecraftAuto = false;
  if (m_minecraftEnabled == value && !wasAuto) return;
  m_minecraftEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setGeforceNowEnabled(bool value) {
  const bool wasAuto = m_geforceNowAuto;
  m_geforceNowAuto = false;
  if (m_geforceNowEnabled == value && !wasAuto) return;
  m_geforceNowEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setXboxCloudEnabled(bool value) {
  const bool wasAuto = m_xboxCloudAuto;
  m_xboxCloudAuto = false;
  if (m_xboxCloudEnabled == value && !wasAuto) return;
  m_xboxCloudEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setBottlesEnabled(bool value) {
  const bool wasAuto = m_bottlesAuto;
  m_bottlesAuto = false;
  if (m_bottlesEnabled == value && !wasAuto) return;
  m_bottlesEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setItchEnabled(bool value) {
  const bool wasAuto = m_itchAuto;
  m_itchAuto = false;
  if (m_itchEnabled == value && !wasAuto) return;
  m_itchEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setScummvmEnabled(bool value) {
  const bool wasAuto = m_scummvmAuto;
  m_scummvmAuto = false;
  if (m_scummvmEnabled == value && !wasAuto) return;
  m_scummvmEnabled = value;
  save();
  emit sourcesChanged();
}

void AppSettings::setNativePortsEnabled(bool value) {
  const bool wasAuto = m_nativePortsAuto;
  m_nativePortsAuto = false;
  if (m_nativePortsEnabled == value && !wasAuto) {
    return;
  }
  m_nativePortsEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::dolphinEnabled() const { return m_dolphinEnabled; }

void AppSettings::setDolphinEnabled(bool value) {
  const bool wasAuto = m_dolphinAuto;
  m_dolphinAuto = false;
  if (m_dolphinEnabled == value && !wasAuto) {
    return;
  }
  m_dolphinEnabled = value;
  save();
  emit sourcesChanged();
}

bool AppSettings::dolphinAutoEnabled() const { return m_dolphinAuto; }

void AppSettings::setDolphinAutoEnabled(bool value) { m_dolphinAuto = value; }

bool AppSettings::shadps4AutoEnabled() const { return m_shadps4Auto; }

void AppSettings::setShadps4AutoEnabled(bool value) { m_shadps4Auto = value; }

bool AppSettings::cemuAutoEnabled() const { return m_cemuAuto; }

void AppSettings::setCemuAutoEnabled(bool value) { m_cemuAuto = value; }

bool AppSettings::melondsAutoEnabled() const { return m_melondsAuto; }

void AppSettings::setMelondsAutoEnabled(bool value) { m_melondsAuto = value; }

bool AppSettings::xeniaAutoEnabled() const { return m_xeniaAuto; }

void AppSettings::setXeniaAutoEnabled(bool value) { m_xeniaAuto = value; }

bool AppSettings::consolePortalsEnabled() const { return m_consolePortalsEnabled; }

void AppSettings::setConsolePortalsEnabled(bool value) {
  if (m_consolePortalsEnabled == value) {
    return;
  }
  m_consolePortalsEnabled = value;
  save();
  emit consolePortalsEnabledChanged();
}

QStringList AppSettings::romFolders() const { return m_romFolders; }

void AppSettings::setRomFolders(const QStringList& value) {
  QStringList normalized;
  for (const QString& entry : value) {
    const QString trimmed = entry.trimmed();
    if (!trimmed.isEmpty() && !normalized.contains(trimmed)) {
      normalized.append(trimmed);
    }
  }
  if (m_romFolders == normalized) {
    return;
  }
  m_romFolders = normalized;
  save();
  emit romFoldersChanged();
}

void AppSettings::addRomFolder(const QString& path, const QString& system) {
  QString local = path.trimmed();
  if (local.startsWith(QLatin1String("file:"))) {
    local = QUrl(local).toLocalFile();
  }
  local = QDir::cleanPath(local);
  const QString console = system.trimmed();
  if (local.isEmpty() || console.isEmpty() || !QFileInfo::exists(local)) {
    return;
  }
  QStringList next = m_romFolders;
  const QString encoded = local + QLatin1Char('|') + console;
  if (next.contains(encoded)) {
    return;
  }
  next.append(encoded);
  setRomFolders(next);
}

void AppSettings::removeRomFolderAt(int index) {
  if (index < 0 || index >= m_romFolders.size()) {
    return;
  }
  QStringList next = m_romFolders;
  next.removeAt(index);
  setRomFolders(next);
}

QStringList AppSettings::consoleLayouts() const { return m_consoleLayouts; }

QString AppSettings::consoleLayout(const QString& system) const {
  const QString id = ConsoleCatalog::idFor(system);
  for (const QString& entry : m_consoleLayouts) {
    const qsizetype split = entry.indexOf(QLatin1Char('='));
    if (split > 0 && entry.left(split) == id) {
      return entry.mid(split + 1) == QLatin1String("library") ? QStringLiteral("library")
                                                               : QStringLiteral("card");
    }
  }
  return QStringLiteral("follow");
}

QString AppSettings::consoleName(const QString& system) const {
  return ConsoleCatalog::displayNameFor(system);
}

void AppSettings::setConsoleLayout(const QString& system, const QString& layout) {
  const QString id = ConsoleCatalog::idFor(system);
  const QString normalized = layout == QLatin1String("card") ? QStringLiteral("card")
                           : layout == QLatin1String("library") ? QStringLiteral("library")
                                                               : QStringLiteral("follow");
  if (id.isEmpty() || consoleLayout(id) == normalized) return;
  QStringList next;
  for (const QString& entry : m_consoleLayouts) {
    if (!entry.startsWith(id + QLatin1Char('='))) next.append(entry);
  }
  if (normalized != QLatin1String("follow")) next.append(id + QLatin1Char('=') + normalized);
  m_consoleLayouts = next;
  save();
  emit consoleLayoutsChanged();
}

QStringList AppSettings::cardSystems() const {
  QStringList systems;
  for (const ConsoleDefinition& console : ConsoleCatalog::all()) {
    if (consoleLayout(console.id) != QLatin1String("library")) {
      systems.append(console.id);
    }
  }
  return systems;
}

QStringList AppSettings::fixedCardSystems() const {
  QStringList systems;
  for (const ConsoleDefinition& console : ConsoleCatalog::all()) {
    if (consoleLayout(console.id) == QLatin1String("card")) systems.append(console.id);
  }
  return systems;
}

QVariantList AppSettings::consoleSystems() const {
  QVariantList systems;
  for (const ConsoleDefinition& console : ConsoleCatalog::all()) {
    systems.append(QVariantMap{{QStringLiteral("id"), console.id},
                               {QStringLiteral("name"), console.displayName},
                               {QStringLiteral("layout"), consoleLayout(console.id)}});
  }
  return systems;
}

bool AppSettings::expandConsoles() const { return m_expandConsoles; }

void AppSettings::setExpandConsoles(bool value) {
  if (m_expandConsoles == value) {
    return;
  }
  m_expandConsoles = value;
  save();
  emit expandConsolesChanged();
}

int AppSettings::consoleExpandLimit() const { return m_consoleExpandLimit; }

void AppSettings::setConsoleExpandLimit(int value) {
  value = qBound(10, value, 100000);
  if (m_consoleExpandLimit == value) {
    return;
  }
  m_consoleExpandLimit = value;
  save();
  emit consoleExpandLimitChanged();
}

bool AppSettings::preferStandaloneEmulators() const { return m_preferStandaloneEmulators; }

void AppSettings::setPreferStandaloneEmulators(bool value) {
  if (m_preferStandaloneEmulators == value) {
    return;
  }
  m_preferStandaloneEmulators = value;
  save();
  emit preferStandaloneEmulatorsChanged();
}

void AppSettings::setHomeButtonOpensGuide(bool value) {
  if (m_homeButtonOpensGuide == value) return;
  m_homeButtonOpensGuide = value;
  save();
  emit homeButtonOpensGuideChanged();
}

bool AppSettings::homeButtonOpensGuideAt(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return true;
  static const QRegularExpression off(QStringLiteral("(?m)^home_button_opens_guide\\s*=\\s*false\\s*$"));
  return !off.match(QString::fromUtf8(file.readAll())).hasMatch();
}

bool AppSettings::closeAfterLaunch() const { return m_closeAfterLaunch; }

void AppSettings::setCloseAfterLaunch(bool value) {
  if (m_closeAfterLaunch == value) {
    return;
  }
  m_closeAfterLaunch = value;
  save();
  emit closeAfterLaunchChanged();
}

void AppSettings::setProtectRetroArchSaves(bool value) {
  if (m_protectRetroArchSaves == value) return;
  m_protectRetroArchSaves = value;
  save();
  emit protectRetroArchSavesChanged();
}

bool AppSettings::trackPlaySessions() const { return m_trackPlaySessions; }

void AppSettings::setTrackPlaySessions(bool value) {
  if (m_trackPlaySessions == value) {
    return;
  }
  m_trackPlaySessions = value;
  save();
  emit trackPlaySessionsChanged();
}

bool AppSettings::pauseUnfocusedSessions() const { return m_pauseUnfocusedSessions; }

void AppSettings::setPauseUnfocusedSessions(bool value) {
  if (m_pauseUnfocusedSessions == value) {
    return;
  }
  m_pauseUnfocusedSessions = value;
  save();
  emit pauseUnfocusedSessionsChanged();
}

void AppSettings::setHighlights(bool value) {
  if (m_highlights == value) return;
  m_highlights = value;
  save();
  emit highlightsChanged();
}

void AppSettings::setHighlightSeconds(int value) {
  value = HighlightSettings::normalizedSeconds(value);
  if (m_highlightSeconds == value) return;
  m_highlightSeconds = value;
  save();
  emit highlightsChanged();
}

void AppSettings::setHighlightAchievements(bool value) {
  if (m_highlightAchievements == value) return;
  m_highlightAchievements = value;
  save();
  emit highlightsChanged();
}

QVariantList AppSettings::highlightLengths() {
  QVariantList lengths;
  for (const int length : HighlightSettings::kClipLengths) lengths.append(length);
  return lengths;
}

QString AppSettings::highlightFolder() { return HighlightSettings::folder(); }

bool AppSettings::highlightRecorderInstalled() { return !ReplayBuffer::findRecorder().isEmpty(); }

void AppSettings::setAsk(bool value) {
  if (m_ask == value) return;
  m_ask = value;
  save();
  if (!m_ask) {
    // Notify any running daemon immediately so in-flight Ask requests cancel and serialize
    // their purge through m_askHistoryPool.
    GuideClient::request({{"action", "ask-disabled"}}, this);
    // Also purge off the GUI thread so turning Ask off works even when omakade-sessiond is
    // stopped without stalling Settings on SQLite busy timeouts.
    const QString dbPath = SessionDatabase::defaultDatabasePath();
    if (QFileInfo::exists(dbPath)) {
      (void)QtConcurrent::run([dbPath] {
        const QString connBase = QStringLiteral("omakade-ask-disable-purge-") +
                                 QUuid::createUuid().toString(QUuid::WithoutBraces);
        QString conn;
        const auto cleanup = qScopeGuard([&conn] {
          if (!conn.isEmpty()) QSqlDatabase::removeDatabase(conn);
        });
        {
          QSqlDatabase db;
          constexpr int kDelaysMs[] = {25, 50, 100, 200};
          bool opened = false;
          for (int attempt = 0; attempt <= 4; ++attempt) {
            const QString tryConn = connBase + QStringLiteral("-%1").arg(attempt);
            if (SessionDatabase::open(db, dbPath, tryConn)) {
              conn = tryConn;
              opened = true;
              break;
            }
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(tryConn);
            if (attempt < 4) QThread::msleep(static_cast<unsigned long>(kDelaysMs[attempt]));
          }
          if (!opened) {
            qWarning("Ask: could not open library database to purge Ask history");
            return;
          }
          QSqlQuery q(db);
          if (!q.exec(QStringLiteral("BEGIN IMMEDIATE"))) {
            qWarning("Ask: could not begin transaction to purge Ask history");
            db.close();
            return;
          }
          QSqlQuery check(db);
          if (!check.exec(QStringLiteral(
                  "SELECT 1 FROM sqlite_master WHERE type='table' AND name='ask_history'"))) {
            q.exec(QStringLiteral("ROLLBACK"));
            db.close();
            return;
          }
          if (check.next() && !q.exec(QStringLiteral("DELETE FROM ask_history"))) {
            qWarning("Ask: failed to delete ask_history rows on disable");
            q.exec(QStringLiteral("ROLLBACK"));
            db.close();
            return;
          }
          if (!q.exec(QStringLiteral("COMMIT"))) {
            qWarning("Ask: failed to commit ask_history purge on disable");
            q.exec(QStringLiteral("ROLLBACK"));
          }
          db.close();
        }
      });
    }
  }
  emit askChanged();
}

QString AppSettings::askAgentName() const {
  return AskAgent::defaultAgent(QDir::homePath()).name;
}

bool AppSettings::askAgentSupported() const {
  return AskAgent::defaultAgent(QDir::homePath()).supported;
}

bool AppSettings::askAgentCanLookUp() const {
  return AskAgent::defaultAgent(QDir::homePath()).canLookUp;
}

void AppSettings::refreshAskAgent() { emit askChanged(); }

namespace {
GuidePlugin::Paths appGuidePluginPaths() {
  return GuidePlugin::defaultPaths(
      QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation),
      QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation),
      QCoreApplication::applicationDirPath());
}
} // namespace

bool AppSettings::barWidgetAvailable() const {
  return GuidePlugin::barWidgetAvailable(appGuidePluginPaths());
}

bool AppSettings::barWidgetEnabled() const {
  return GuidePlugin::barWidgetEnabled(appGuidePluginPaths());
}

void AppSettings::setBarWidgetEnabled(bool enabled) {
  if (GuidePlugin::setBarWidgetEnabled(appGuidePluginPaths(), enabled)) {
    emit barWidgetChanged();
  }
}

void AppSettings::setGameModeByDefault(bool value) {
  if (m_gameModeByDefault == value) return;
  m_gameModeByDefault = value;
  save();
  emit gamingToolsChanged();
}

void AppSettings::setMangoHudOverlayByDefault(bool value) {
  if (m_mangoHudOverlayByDefault == value) return;
  m_mangoHudOverlayByDefault = value;
  save();
  emit gamingToolsChanged();
}

bool AppSettings::gameModeInstalled() { return GamingTools::installed().gamemode; }
bool AppSettings::mangoHudInstalled() { return GamingTools::installed().mangohud; }
bool AppSettings::gamescopeInstalled() { return GamingTools::installed().gamescope; }

QString AppSettings::gamingToolsHint() {
  const auto tools = GamingTools::installed();
  if (tools.gamemode && tools.mangohud && tools.gamescope) return {};
  if (!QStandardPaths::findExecutable(QStringLiteral("omarchy-install-gaming-tools")).isEmpty() ||
      QFileInfo::exists(QStringLiteral("/usr/share/omarchy/bin/omarchy-install-gaming-tools")))
    return QStringLiteral("Install Gaming Tools from the Omarchy menu (Install > Gaming).");
  return QStringLiteral("Install the gamemode, mangohud and gamescope packages.");
}

bool AppSettings::discordPresence() const { return m_discordPresence; }

void AppSettings::setDiscordPresence(bool value) {
  if (m_discordPresence == value) {
    return;
  }
  m_discordPresence = value;
  save();
  emit discordPresenceChanged();
}

QString AppSettings::discordClientId() const { return m_discordClientId; }

void AppSettings::setDiscordClientId(const QString& value) {
  const QString normalized = value.trimmed();
  if (m_discordClientId == normalized) {
    return;
  }
  m_discordClientId = normalized;
  save();
  emit discordClientIdChanged();
}

bool AppSettings::couchModeEnabled() const { return m_couchModeEnabled; }

void AppSettings::setCouchModeEnabled(bool value) {
  if (m_couchModeEnabled == value) {
    return;
  }
  m_couchModeEnabled = value;
  save();
  emit couchModeEnabledChanged();
}

QString AppSettings::couchLibraryView() const { return m_couchLibraryView; }

void AppSettings::setCouchLibraryView(const QString& value) {
  const QString normalized = value == QStringLiteral("grid") ? value : QStringLiteral("detail");
  if (m_couchLibraryView == normalized) {
    return;
  }
  m_couchLibraryView = normalized;
  save();
  emit couchLibraryViewChanged();
}

int AppSettings::librarySortMode() const { return m_librarySortMode; }

void AppSettings::setLibrarySortMode(int value) {
  if (value < 0 || value >= kSortModeNames.size()) {
    value = 0;
  }
  if (m_librarySortMode == value) {
    return;
  }
  m_librarySortMode = value;
  save();
  emit librarySortModeChanged();
}

QString AppSettings::defaultPath() {
  return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
         QStringLiteral("/omakade/config.toml");
}

void AppSettings::load() {
  QFile file(m_path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return;
  }
  const QString contents = QString::fromUtf8(file.readAll());
  const QRegularExpression pathsExpression(QStringLiteral("(?m)^gog_library_paths[ \t]*=[ \t]*(\\[[^\\r\\n]*\\])[ \t]*$"));
  const auto pathsMatch = pathsExpression.match(contents);
  if (pathsMatch.hasMatch()) {
    const auto paths = QJsonDocument::fromJson(pathsMatch.captured(1).toUtf8()).array();
    for (const auto& value : paths) {
      if (!value.isString()) continue;
      const QString path = normalizedLibraryPath(value.toString());
      if (!path.isEmpty() && !m_gogLibraryPaths.contains(path) && m_gogLibraryPaths.size() < 64)
        m_gogLibraryPaths.append(path);
    }
  }
  // Older versions wrote reduced_motion = false on every save, so only true is a choice.
  const QRegularExpression motion(
      QStringLiteral("(?m)^motion\\s*=\\s*\"(system|reduced|full)\"\\s*$"));
  const QRegularExpressionMatch motionMatch = motion.match(contents);
  const QRegularExpression legacyMotion(QStringLiteral("(?m)^reduced_motion\\s*=\\s*true\\s*$"));
  if (motionMatch.hasMatch()) {
    m_motionPreference = motionMatch.captured(1);
  } else if (legacyMotion.match(contents).hasMatch()) {
    m_motionPreference = QStringLiteral("reduced");
  }
  const QRegularExpressionMatch textSizeMatch =
      QRegularExpression(QStringLiteral("(?m)^text_size\\s*=\\s*(\\d+)\\s*$")).match(contents);
  if (textSizeMatch.hasMatch() && validTextSizePreference(textSizeMatch.captured(1).toInt())) {
    m_textSizePreference = textSizeMatch.captured(1).toInt();
  }
  const QRegularExpression limit(QStringLiteral("(?m)^artwork_cache_limit_mb\\s*=\\s*(\\d+)\\s*$"));
  const QRegularExpressionMatch limitMatch = limit.match(contents);
  if (limitMatch.hasMatch()) {
    m_artworkCacheLimitMb = qBound(128, limitMatch.captured(1).toInt(), 8192);
  }
  const QRegularExpression steamId(
      QStringLiteral("(?m)^steam_id\\s*=\\s*\"(7656119[0-9]{10})\"\\s*$"));
  const QRegularExpressionMatch steamIdMatch = steamId.match(contents);
  if (steamIdMatch.hasMatch()) {
    m_steamId = steamIdMatch.captured(1);
  }
  const QRegularExpression igdbClientId(
      QStringLiteral("(?m)^igdb_client_id\\s*=\\s*\"([A-Za-z0-9]{5,64})\"\\s*$"));
  const QRegularExpressionMatch igdbClientIdMatch = igdbClientId.match(contents);
  if (igdbClientIdMatch.hasMatch()) {
    m_igdbClientId = igdbClientIdMatch.captured(1);
  }
  // Digits only: a Discord application id is a snowflake, and validating it here
  // keeps a malformed value from reaching the socket.
  const QRegularExpression discordClientId(
      QStringLiteral("(?m)^discord_client_id\\s*=\\s*\"([0-9]{5,32})\"\\s*$"));
  const QRegularExpressionMatch discordClientIdMatch = discordClientId.match(contents);
  m_discordClientId =
      discordClientIdMatch.hasMatch() ? discordClientIdMatch.captured(1) : QString{};
  const QRegularExpression retroAchievementsUsername(
      QStringLiteral("(?m)^retroachievements_username\\s*=\\s*\"([A-Za-z0-9_-]{2,20})\"\\s*$"));
  const QRegularExpressionMatch retroAchievementsUsernameMatch =
      retroAchievementsUsername.match(contents);
  if (retroAchievementsUsernameMatch.hasMatch()) {
    m_retroAchievementsUsername = retroAchievementsUsernameMatch.captured(1);
  }
  const auto readJsonString = [&contents](const QString& key) {
    const auto match =
        QRegularExpression(QStringLiteral("(?m)^%1\\s*=\\s*(\"[^\\r\\n]*\")\\s*$").arg(key))
            .match(contents);
    if (!match.hasMatch())
      return QString{};
    return QJsonDocument::fromJson(
               QByteArrayLiteral("[") + match.captured(1).toUtf8() + QByteArrayLiteral("]"))
        .array()
        .at(0)
        .toString();
  };
  {
    static const QRegularExpression epicAccount(QStringLiteral("^[0-9a-f]{32}$"));
    const QString id = readJsonString(QStringLiteral("epic_account_id"));
    m_epicAccountId = epicAccount.match(id).hasMatch() ? id : QString{};
    m_epicDisplayName = m_epicAccountId.isEmpty()
                            ? QString{}
                            : readJsonString(QStringLiteral("epic_display_name")).simplified().left(64);
  }
  m_rommUrl = normalizedRommUrl(readJsonString(QStringLiteral("romm_url")));
  m_rommLibraryRoot =
      normalizedLibraryPath(readJsonString(QStringLiteral("romm_library_root")));
  m_rommHttpApprovedUrl = normalizedRommUrl(readJsonString(QStringLiteral("romm_http_approved")));
  const auto readEnabled = [&contents](const QString& key, bool fallback) {
    const QRegularExpression expression(
        QStringLiteral("(?m)^%1\\s*=\\s*(true|false)\\s*$").arg(key));
    const QRegularExpressionMatch match = expression.match(contents);
    return match.hasMatch() ? match.captured(1) == QStringLiteral("true") : fallback;
  };
  m_steamEnabled = readEnabled(QStringLiteral("steam_enabled"), true);
  m_lutrisEnabled = readEnabled(QStringLiteral("lutris_enabled"), true);
  m_heroicEnabled = readEnabled(QStringLiteral("heroic_enabled"), true);
  m_gogEnabled = readEnabled(QStringLiteral("gog_enabled"), true);
  m_faugusEnabled = readEnabled(QStringLiteral("faugus_enabled"), true);
  m_retroArchEnabled = readEnabled(QStringLiteral("retroarch_enabled"), true);
  const QRegularExpression pcsx2Key(
      QStringLiteral("(?m)^pcsx2_enabled\\s*=\\s*(true|false)\\s*$"));
  m_pcsx2Auto = !pcsx2Key.match(contents).hasMatch();
  m_pcsx2Enabled = readEnabled(QStringLiteral("pcsx2_enabled"), false);
  const QRegularExpression rpcs3Key(
      QStringLiteral("(?m)^rpcs3_enabled\\s*=\\s*(true|false)\\s*$"));
  m_rpcs3Auto = !rpcs3Key.match(contents).hasMatch();
  m_rpcs3Enabled = readEnabled(QStringLiteral("rpcs3_enabled"), false);
  const QRegularExpression ppssppKey(
      QStringLiteral("(?m)^ppsspp_enabled\\s*=\\s*(true|false)\\s*$"));
  m_ppssppAuto = !ppssppKey.match(contents).hasMatch();
  m_ppssppEnabled = readEnabled(QStringLiteral("ppsspp_enabled"), false);
  const QRegularExpression ryujinxKey(
      QStringLiteral("(?m)^ryujinx_enabled\\s*=\\s*(true|false)\\s*$"));
  m_ryujinxAuto = !ryujinxKey.match(contents).hasMatch();
  m_ryujinxEnabled = readEnabled(QStringLiteral("ryujinx_enabled"), false);
  const QRegularExpression shadps4Key(
      QStringLiteral("(?m)^shadps4_enabled\\s*=\\s*(true|false)\\s*$"));
  m_shadps4Auto = !shadps4Key.match(contents).hasMatch();
  m_shadps4Enabled = readEnabled(QStringLiteral("shadps4_enabled"), false);
  const QRegularExpression cemuKey(
      QStringLiteral("(?m)^cemu_enabled\\s*=\\s*(true|false)\\s*$"));
  m_cemuAuto = !cemuKey.match(contents).hasMatch();
  m_cemuEnabled = readEnabled(QStringLiteral("cemu_enabled"), false);
  const QRegularExpression melondsKey(
      QStringLiteral("(?m)^melonds_enabled\\s*=\\s*(true|false)\\s*$"));
  m_melondsAuto = !melondsKey.match(contents).hasMatch();
  m_melondsEnabled = readEnabled(QStringLiteral("melonds_enabled"), false);
  const QRegularExpression xeniaKey(
      QStringLiteral("(?m)^xenia_enabled\\s*=\\s*(true|false)\\s*$"));
  m_xeniaAuto = !xeniaKey.match(contents).hasMatch();
  m_xeniaEnabled = readEnabled(QStringLiteral("xenia_enabled"), false);
  const QRegularExpression lichiiKey(
      QStringLiteral("(?m)^lichii_enabled\\s*=\\s*(true|false)\\s*$"));
  m_lichiiAuto = !lichiiKey.match(contents).hasMatch();
  m_lichiiEnabled = readEnabled(QStringLiteral("lichii_enabled"), false);
  const QRegularExpression kytyKey(QStringLiteral("(?m)^kyty_enabled\\s*=\\s*(true|false)\\s*$"));
  m_kytyAuto = !kytyKey.match(contents).hasMatch();
  m_kytyEnabled = readEnabled(QStringLiteral("kyty_enabled"), false);
  const QRegularExpression nativePortsKey(
      QStringLiteral("(?m)^native_ports_enabled\\s*=\\s*(true|false)\\s*$"));
  m_nativePortsAuto = !nativePortsKey.match(contents).hasMatch();
  m_nativePortsEnabled = readEnabled(QStringLiteral("native_ports_enabled"), false);
  const QRegularExpression gameVibesKey(
      QStringLiteral("(?m)^game_vibes_enabled\\s*=\\s*(true|false)\\s*$"));
  m_gameVibesAuto = !gameVibesKey.match(contents).hasMatch();
  m_gameVibesEnabled = readEnabled(QStringLiteral("game_vibes_enabled"), false);
  const auto loadAutoSource = [&](const QString& key, bool& enabledField, bool& autoField) {
    const QRegularExpression re(
        QStringLiteral("(?m)^%1\\s*=\\s*(true|false)\\s*$").arg(key));
    autoField = !re.match(contents).hasMatch();
    enabledField = readEnabled(key, false);
  };
  loadAutoSource(QStringLiteral("minecraft_enabled"), m_minecraftEnabled, m_minecraftAuto);
  loadAutoSource(QStringLiteral("geforcenow_enabled"), m_geforceNowEnabled, m_geforceNowAuto);
  loadAutoSource(QStringLiteral("xboxcloud_enabled"), m_xboxCloudEnabled, m_xboxCloudAuto);
  loadAutoSource(QStringLiteral("bottles_enabled"), m_bottlesEnabled, m_bottlesAuto);
  loadAutoSource(QStringLiteral("itch_enabled"), m_itchEnabled, m_itchAuto);
  loadAutoSource(QStringLiteral("scummvm_enabled"), m_scummvmEnabled, m_scummvmAuto);
  const QRegularExpression dolphinKey(QStringLiteral("(?m)^dolphin_enabled\\s*=\\s*(true|false)\\s*$"));
  m_dolphinAuto = !dolphinKey.match(contents).hasMatch();
  m_dolphinEnabled = readEnabled(QStringLiteral("dolphin_enabled"), false);
  m_consolePortalsEnabled = readEnabled(QStringLiteral("console_portals_enabled"), true);
  m_preferStandaloneEmulators = readEnabled(QStringLiteral("prefer_standalone_emulators"), false);
  m_gameModeByDefault = readEnabled(QStringLiteral("gamemode_by_default"), false);
  m_mangoHudOverlayByDefault = readEnabled(QStringLiteral("mangohud_overlay_by_default"), false);
  m_homeButtonOpensGuide = readEnabled(QStringLiteral("home_button_opens_guide"), true);
  const QRegularExpression consoleLayouts(
      QStringLiteral("(?ms)^console_layouts\\s*=\\s*\"\"\"(.*?)\"\"\"\\s*$"));
  const QRegularExpressionMatch consoleLayoutsMatch = consoleLayouts.match(contents);
  if (consoleLayoutsMatch.hasMatch()) {
    static const QRegularExpression valid(QStringLiteral("^[a-z0-9]+=(card|library)$"));
    for (const QString& entry : consoleLayoutsMatch.captured(1).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
      if (valid.match(entry.trimmed()).hasMatch()) {
        m_consoleLayouts.append(entry.trimmed());
      }
    }
  }
  m_expandConsoles = readEnabled(QStringLiteral("expand_consoles"), false);
  const QRegularExpression expandLimit(QStringLiteral("(?m)^console_expand_limit\\s*=\\s*(\\d+)\\s*$"));
  const QRegularExpressionMatch expandLimitMatch = expandLimit.match(contents);
  if (expandLimitMatch.hasMatch()) {
    m_consoleExpandLimit = qBound(10, expandLimitMatch.captured(1).toInt(), 100000);
  }
  const QRegularExpression romFolders(
      QStringLiteral("(?ms)^rom_folders\\s*=\\s*\"\"\"(.*?)\"\"\"\\s*$"));
  const QRegularExpressionMatch romFoldersMatch = romFolders.match(contents);
  if (romFoldersMatch.hasMatch()) {
    m_romFolders = romFoldersMatch.captured(1).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  }
  m_battleNetEnabled = readEnabled(QStringLiteral("battlenet_enabled"), true);
  m_xodusEnabled = readEnabled(QStringLiteral("xodus_enabled"), true);
  m_epicEnabled = readEnabled(QStringLiteral("epic_enabled"), true);
  m_rommEnabled = readEnabled(QStringLiteral("romm_enabled"), false);
  m_protonDbEnabled = readEnabled(QStringLiteral("protondb_enabled"), false);
  m_protonDbBadges = readEnabled(QStringLiteral("protondb_badges"), false);
  m_metadataAutoIdentify = readEnabled(QStringLiteral("metadata_auto_identify"), true);
  m_closeAfterLaunch = readEnabled(QStringLiteral("close_after_launch"), false);
  m_pauseUnfocusedSessions = readEnabled(QStringLiteral("pause_unfocused_sessions"), false);
  m_statsPeriod = contents.contains(QRegularExpression(QStringLiteral("(?m)^stats_period\\s*=\\s*\"all\"\\s*$")))
                      ? QStringLiteral("all") : QStringLiteral("year");
  m_discordPresence = readEnabled(QStringLiteral("discord_presence"), false);
  {
    // The recorder in omakade-sessiond reads the same keys with the same parser.
    const auto highlights = HighlightSettings::parse(contents);
    m_highlights = highlights.enabled;
    m_highlightSeconds = highlights.clipSeconds;
    m_highlightAchievements = highlights.achievementClips;
  }
  m_ask = AskAgent::enabled(contents);
  m_protectRetroArchSaves = readEnabled(QStringLiteral("protect_retroarch_saves"), true);
  m_trackPlaySessions = readEnabled(QStringLiteral("track_play_sessions"), true);
  m_couchModeEnabled = readEnabled(QStringLiteral("couch_mode_enabled"), false);
  for (const auto& name : {QStringLiteral("cover_size"), QStringLiteral("couch_cover_size")}) {
    const auto match = QRegularExpression(QStringLiteral("(?m)^%1\\s*=\\s*(-?[0-9]+)\\s*$").arg(name)).match(contents);
    if (match.hasMatch()) {
      bool valid = false; const int value = match.captured(1).toInt(&valid);
      if (valid) (name == QStringLiteral("cover_size") ? m_coverSize : m_couchCoverSize) = qBound(60, value, 160);
    }
  }
  const QRegularExpression couchLibraryView(
      QStringLiteral("(?m)^couch_library_view\\s*=\\s*\"(detail|grid)\"\\s*$"));
  const QRegularExpressionMatch couchLibraryViewMatch = couchLibraryView.match(contents);
  if (couchLibraryViewMatch.hasMatch()) {
    m_couchLibraryView = couchLibraryViewMatch.captured(1);
  }
  const QRegularExpression sortMode(
      QStringLiteral("(?m)^library_sort_mode\\s*=\\s*\"(title|recent|playtime|rating|popularity|installed|size)\"\\s*$"));
  const QRegularExpressionMatch sortModeMatch = sortMode.match(contents);
  if (sortModeMatch.hasMatch()) {
    m_librarySortMode = static_cast<int>(kSortModeNames.indexOf(sortModeMatch.captured(1)));
  }
  m_sunshineOmakadeApp = readEnabled(QStringLiteral("sunshine_omakade_app"), false);
  m_sunshineGameApps = readEnabled(QStringLiteral("sunshine_game_apps"), false);
  m_saveSyncEnabled = readEnabled(QStringLiteral("save_sync_enabled"), false);
  const QRegularExpression syncFolderRe(QStringLiteral("(?m)^save_sync_folder\\s*=\\s*(\"(?:[^\"\\\\]|\\\\.)*\")\\s*$"));
  const auto syncFolderMatch = syncFolderRe.match(contents);
  if (syncFolderMatch.hasMatch()) {
    const auto arr = QJsonDocument::fromJson("[" + syncFolderMatch.captured(1).toUtf8() + "]").array();
    if (!arr.isEmpty() && arr.first().isString()) m_saveSyncFolder = arr.first().toString().trimmed();
  }
}

void AppSettings::setSaveSyncEnabled(bool value) {
  if (m_saveSyncEnabled == value) return;
  m_saveSyncEnabled = value;
  save();
  emit saveSyncChanged();
}

void AppSettings::setSaveSyncFolder(const QString& value) {
  const QString trimmed = value.trimmed();
  if (m_saveSyncFolder == trimmed) return;
  m_saveSyncFolder = trimmed;
  save();
  emit saveSyncChanged();
}

bool AppSettings::sunshineOmakadeApp() const { return m_sunshineOmakadeApp; }

void AppSettings::setSunshineOmakadeApp(bool value) {
  if (m_sunshineOmakadeApp == value) {
    return;
  }
  m_sunshineOmakadeApp = value;
  save();
  emit sunshineChanged();
}

bool AppSettings::sunshineGameApps() const { return m_sunshineGameApps; }

void AppSettings::setSunshineGameApps(bool value) {
  if (m_sunshineGameApps == value) {
    return;
  }
  m_sunshineGameApps = value;
  save();
  emit sunshineChanged();
}

bool AppSettings::save() {
  const auto failed = [this] {
    emit saveFailed(QStringLiteral("Settings could not be saved. Recent changes may be lost when Omakade closes."));
    return false;
  };
  // Only a folder created here is made private; a test path may sit in the shared temp dir.
  const QString folder = QFileInfo(m_path).absolutePath();
  if (!QFileInfo::exists(folder))
    PrivateStorage::makeDirectory(folder);
  QSaveFile file(m_path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    return failed();
  }
  // Emulator source keys are written only once their state is explicit (detection
  // completed or the user chose a value); while auto-detection is pending the keys
  // stay absent so a later emulator installation can still enable its source.
  QString contents =
      QStringLiteral("reduced_motion = %1\nartwork_cache_limit_mb = %2\nsteam_id = \"%3\"\n"
                     "igdb_client_id = \"%4\"\nretroachievements_username = \"%5\"\n"
                     "steam_enabled = %6\nlutris_enabled = %7\nheroic_enabled = %8\n"
                     "gog_enabled = %9\nfaugus_enabled = %10\nretroarch_enabled = %11\n"
                     "battlenet_enabled = %12\nxodus_enabled = %13\nepic_enabled = %14\n")
          .arg(m_motionPreference == QStringLiteral("reduced") ? QStringLiteral("true")
                                                                : QStringLiteral("false"))
          .arg(m_artworkCacheLimitMb)
          .arg(m_steamId)
          .arg(m_igdbClientId)
          .arg(m_retroAchievementsUsername)
          .arg(m_steamEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_lutrisEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_heroicEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_gogEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_faugusEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_retroArchEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_battleNetEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_xodusEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          .arg(m_epicEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  if (!m_pcsx2Auto) {
    contents += QStringLiteral("pcsx2_enabled = %1\n")
                    .arg(m_pcsx2Enabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_rpcs3Auto) {
    contents += QStringLiteral("rpcs3_enabled = %1\n")
                    .arg(m_rpcs3Enabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_ppssppAuto) {
    contents += QStringLiteral("ppsspp_enabled = %1\n")
                    .arg(m_ppssppEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_ryujinxAuto) {
    contents += QStringLiteral("ryujinx_enabled = %1\n")
                    .arg(m_ryujinxEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_shadps4Auto) {
    contents += QStringLiteral("shadps4_enabled = %1\n")
                    .arg(m_shadps4Enabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_cemuAuto) {
    contents += QStringLiteral("cemu_enabled = %1\n")
                    .arg(m_cemuEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_melondsAuto) {
    contents += QStringLiteral("melonds_enabled = %1\n")
                    .arg(m_melondsEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_xeniaAuto) {
    contents += QStringLiteral("xenia_enabled = %1\n")
                    .arg(m_xeniaEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_lichiiAuto) {
    contents += QStringLiteral("lichii_enabled = %1\n")
                    .arg(m_lichiiEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_kytyAuto) {
    contents += QStringLiteral("kyty_enabled = %1\n")
                    .arg(m_kytyEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_nativePortsAuto) {
    contents += QStringLiteral("native_ports_enabled = %1\n")
                    .arg(m_nativePortsEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  if (!m_gameVibesAuto) {
    contents += QStringLiteral("game_vibes_enabled = %1\n")
                    .arg(m_gameVibesEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  const auto writeAutoSource = [&](const QString& key, bool enabledField, bool autoField) {
    if (!autoField) {
      contents += QStringLiteral("%1 = %2\n")
                      .arg(key, enabledField ? QStringLiteral("true") : QStringLiteral("false"));
    }
  };
  writeAutoSource(QStringLiteral("minecraft_enabled"), m_minecraftEnabled, m_minecraftAuto);
  writeAutoSource(QStringLiteral("geforcenow_enabled"), m_geforceNowEnabled, m_geforceNowAuto);
  writeAutoSource(QStringLiteral("xboxcloud_enabled"), m_xboxCloudEnabled, m_xboxCloudAuto);
  writeAutoSource(QStringLiteral("bottles_enabled"), m_bottlesEnabled, m_bottlesAuto);
  writeAutoSource(QStringLiteral("itch_enabled"), m_itchEnabled, m_itchAuto);
  writeAutoSource(QStringLiteral("scummvm_enabled"), m_scummvmEnabled, m_scummvmAuto);
  if (!m_dolphinAuto) {
    contents += QStringLiteral("dolphin_enabled = %1\n")
                    .arg(m_dolphinEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  }
  contents += QStringLiteral("console_portals_enabled = %1\n")
                  .arg(m_consolePortalsEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  contents += QStringLiteral("prefer_standalone_emulators = %1\n")
                  .arg(m_preferStandaloneEmulators ? QStringLiteral("true")
                                                   : QStringLiteral("false"));
  contents += QStringLiteral("gamemode_by_default = %1\nmangohud_overlay_by_default = %2\n")
                  .arg(m_gameModeByDefault ? "true" : "false")
                  .arg(m_mangoHudOverlayByDefault ? "true" : "false");
  contents += QStringLiteral("home_button_opens_guide = %1\n").arg(m_homeButtonOpensGuide ? "true" : "false");
  contents += QStringLiteral("protect_retroarch_saves = %1\n").arg(m_protectRetroArchSaves ? "true" : "false");
  contents += QStringLiteral("rom_folders = \"\"\"\n%1\"\"\"\n").arg(m_romFolders.join('\n'));
  contents += QStringLiteral("console_layouts = \"\"\"\n%1\"\"\"\n").arg(m_consoleLayouts.join('\n'));
  contents += QStringLiteral("expand_consoles = %1\nconsole_expand_limit = %2\n")
                  .arg(m_expandConsoles ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(m_consoleExpandLimit);
  contents += QStringLiteral("close_after_launch = %1\n"
                             "track_play_sessions = %7\n"
                             "pause_unfocused_sessions = %8\n"
                             "discord_presence = %9\n"
                             "couch_mode_enabled = %2\n"
                             "couch_library_view = \"%3\"\n"
                             "library_sort_mode = \"%6\"\n"
                             "sunshine_omakade_app = %4\nsunshine_game_apps = %5\n")
                  .arg(m_closeAfterLaunch ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(m_couchModeEnabled ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(m_couchLibraryView)
                  .arg(m_sunshineOmakadeApp ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(m_sunshineGameApps ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(kSortModeNames.value(m_librarySortMode))
                  .arg(m_trackPlaySessions ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(m_pauseUnfocusedSessions ? QStringLiteral("true")
                                                : QStringLiteral("false"))
                  .arg(m_discordPresence ? QStringLiteral("true") : QStringLiteral("false"));
  contents += QStringLiteral("stats_period = \"%1\"\n").arg(m_statsPeriod);
  contents += QStringLiteral("motion = \"%1\"\n").arg(m_motionPreference);
  // 0 follows the desktop's text scaling factor.
  contents += QStringLiteral("text_size = %1\n").arg(m_textSizePreference);
  contents += QStringLiteral("cover_size = %1\ncouch_cover_size = %2\n").arg(m_coverSize).arg(m_couchCoverSize);
  contents += QStringLiteral("gog_library_paths = ") +
              QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(m_gogLibraryPaths))
                                   .toJson(QJsonDocument::Compact)) + QLatin1Char('\n');
  // Written separately from the block above, whose positional arguments are already
  // at their limit, and it must round-trip so a hand-written id is not lost on save.
  contents += QStringLiteral("discord_client_id = \"%1\"\n").arg(m_discordClientId);
  contents += QStringLiteral("protondb_enabled = %1\n").arg(m_protonDbEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  contents += QStringLiteral("highlights = %1\nhighlight_seconds = %2\nhighlight_achievements = %3\n")
                  .arg(m_highlights ? QStringLiteral("true") : QStringLiteral("false"))
                  .arg(m_highlightSeconds)
                  .arg(m_highlightAchievements ? QStringLiteral("true") : QStringLiteral("false"));
  contents += QStringLiteral("ask = %1\n").arg(m_ask ? QStringLiteral("true") : QStringLiteral("false"));
  contents += QStringLiteral("protondb_badges = %1\n").arg(m_protonDbBadges ? QStringLiteral("true") : QStringLiteral("false"));
  contents += QStringLiteral("metadata_auto_identify = %1\n").arg(m_metadataAutoIdentify ? QStringLiteral("true") : QStringLiteral("false"));
  const auto jsonString = [](const QString& value) {
    const QByteArray array = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
  };
  contents += QStringLiteral("romm_enabled = %1\nromm_url = %2\nromm_library_root = %3\n")
                  .arg(m_rommEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                       jsonString(m_rommUrl), jsonString(m_rommLibraryRoot));
  if (!m_rommHttpApprovedUrl.isEmpty())
    contents += QStringLiteral("romm_http_approved = %1\n").arg(jsonString(m_rommHttpApprovedUrl));
  if (!m_epicAccountId.isEmpty()) {
    contents += QStringLiteral("epic_account_id = %1\nepic_display_name = %2\n")
                    .arg(jsonString(m_epicAccountId), jsonString(m_epicDisplayName));
  }
  contents += QStringLiteral("save_sync_enabled = %1\n")
                  .arg(m_saveSyncEnabled ? QStringLiteral("true") : QStringLiteral("false"));
  if (!m_saveSyncFolder.isEmpty())
    contents += QStringLiteral("save_sync_folder = %1\n").arg(jsonString(m_saveSyncFolder));
  const QByteArray encoded = contents.toUtf8();
  if (file.write(encoded) != encoded.size() || !file.commit())
    return failed();
  PrivateStorage::restrictFile(m_path);
  return true;
}

void AppSettings::setCoverSize(int value) {
  value = qBound(60, value, 160);
  if (m_coverSize == value) return;
  m_coverSize = value; save(); emit coverSizeChanged();
}
void AppSettings::setCouchCoverSize(int value) {
  value = qBound(60, value, 160);
  if (m_couchCoverSize == value) return;
  m_couchCoverSize = value; save(); emit couchCoverSizeChanged();
}

void AppSettings::setStatsPeriod(const QString& value) {
  const QString period = value == QStringLiteral("all") ? value : QStringLiteral("year");
  if (period == m_statsPeriod) return;
  const QString previous = m_statsPeriod;
  m_statsPeriod = period;
  if (!save()) { m_statsPeriod = previous; return; }
  emit statsPeriodChanged();
}
