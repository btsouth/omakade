#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

class AppSettings final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString statsPeriod READ statsPeriod WRITE setStatsPeriod NOTIFY statsPeriodChanged)
  Q_PROPERTY(
      bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY reducedMotionChanged)
  Q_PROPERTY(QString motionPreference READ motionPreference WRITE setMotionPreference NOTIFY
                 reducedMotionChanged)
  Q_PROPERTY(bool systemReducedMotion READ systemReducedMotion NOTIFY reducedMotionChanged)
  Q_PROPERTY(int textSizePreference READ textSizePreference WRITE setTextSizePreference NOTIFY
                 textSizeChanged)
  Q_PROPERTY(int systemTextSize READ systemTextSize NOTIFY textSizeChanged)
  Q_PROPERTY(int textSize READ textSize NOTIFY textSizeChanged)
  Q_PROPERTY(QList<int> textSizes READ textSizes CONSTANT)
  Q_PROPERTY(int artworkCacheLimitMb READ artworkCacheLimitMb WRITE setArtworkCacheLimitMb NOTIFY
                 artworkCacheLimitMbChanged)
  Q_PROPERTY(bool protonDbEnabled READ protonDbEnabled WRITE setProtonDbEnabled NOTIFY protonDbEnabledChanged)
  Q_PROPERTY(bool protonDbBadges READ protonDbBadges WRITE setProtonDbBadges NOTIFY protonDbBadgesChanged)
  Q_PROPERTY(bool metadataAutoIdentify READ metadataAutoIdentify WRITE setMetadataAutoIdentify NOTIFY
                 metadataAutoIdentifyChanged)
  Q_PROPERTY(QString steamId READ steamId WRITE setSteamId NOTIFY steamIdChanged)
  Q_PROPERTY(
      QString igdbClientId READ igdbClientId WRITE setIgdbClientId NOTIFY igdbClientIdChanged)
  Q_PROPERTY(QString discordClientId READ discordClientId WRITE setDiscordClientId NOTIFY
                 discordClientIdChanged)
  Q_PROPERTY(QString retroAchievementsUsername READ retroAchievementsUsername WRITE
                 setRetroAchievementsUsername NOTIFY retroAchievementsUsernameChanged)
  Q_PROPERTY(bool steamEnabled READ steamEnabled WRITE setSteamEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool lutrisEnabled READ lutrisEnabled WRITE setLutrisEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool heroicEnabled READ heroicEnabled WRITE setHeroicEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool gogEnabled READ gogEnabled WRITE setGogEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool faugusEnabled READ faugusEnabled WRITE setFaugusEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool xodusEnabled READ xodusEnabled WRITE setXodusEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool epicEnabled READ epicEnabled WRITE setEpicEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(
      bool retroArchEnabled READ retroArchEnabled WRITE setRetroArchEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool pcsx2Enabled READ pcsx2Enabled WRITE setPcsx2Enabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool rpcs3Enabled READ rpcs3Enabled WRITE setRpcs3Enabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool ppssppEnabled READ ppssppEnabled WRITE setPpssppEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool ryujinxEnabled READ ryujinxEnabled WRITE setRyujinxEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool shadps4Enabled READ shadps4Enabled WRITE setShadps4Enabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool cemuEnabled READ cemuEnabled WRITE setCemuEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(
      bool melondsEnabled READ melondsEnabled WRITE setMelondsEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool xeniaEnabled READ xeniaEnabled WRITE setXeniaEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool lichiiEnabled READ lichiiEnabled WRITE setLichiiEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool kytyEnabled READ kytyEnabled WRITE setKytyEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool nativePortsEnabled READ nativePortsEnabled WRITE setNativePortsEnabled NOTIFY
                 sourcesChanged)
  Q_PROPERTY(bool gameVibesEnabled READ gameVibesEnabled WRITE setGameVibesEnabled NOTIFY
                 sourcesChanged)
  Q_PROPERTY(bool minecraftEnabled READ minecraftEnabled WRITE setMinecraftEnabled NOTIFY
                 sourcesChanged)
  Q_PROPERTY(bool geforceNowEnabled READ geforceNowEnabled WRITE setGeforceNowEnabled NOTIFY
                 sourcesChanged)
  Q_PROPERTY(bool xboxCloudEnabled READ xboxCloudEnabled WRITE setXboxCloudEnabled NOTIFY
                 sourcesChanged)
  Q_PROPERTY(bool bottlesEnabled READ bottlesEnabled WRITE setBottlesEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool itchEnabled READ itchEnabled WRITE setItchEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool scummvmEnabled READ scummvmEnabled WRITE setScummvmEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool dolphinEnabled READ dolphinEnabled WRITE setDolphinEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(
      bool battleNetEnabled READ battleNetEnabled WRITE setBattleNetEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(bool rommEnabled READ rommEnabled WRITE setRommEnabled NOTIFY sourcesChanged)
  Q_PROPERTY(QString rommUrl READ rommUrl WRITE setRommUrl NOTIFY rommConfigurationChanged)
  Q_PROPERTY(QString rommLibraryRoot READ rommLibraryRoot WRITE setRommLibraryRoot NOTIFY
                 rommConfigurationChanged)
  Q_PROPERTY(bool rommHttpApproved READ rommHttpApproved WRITE setRommHttpApproved NOTIFY
                 rommConfigurationChanged)
  Q_PROPERTY(bool consolePortalsEnabled READ consolePortalsEnabled WRITE setConsolePortalsEnabled
                 NOTIFY consolePortalsEnabledChanged)
  Q_PROPERTY(QStringList romFolders READ romFolders WRITE setRomFolders NOTIFY romFoldersChanged)
  Q_PROPERTY(QStringList consoleLayouts READ consoleLayouts NOTIFY consoleLayoutsChanged)
  Q_PROPERTY(QStringList cardSystems READ cardSystems NOTIFY consoleLayoutsChanged)
  Q_PROPERTY(QStringList fixedCardSystems READ fixedCardSystems NOTIFY consoleLayoutsChanged)
  Q_PROPERTY(QVariantList consoleSystems READ consoleSystems NOTIFY consoleLayoutsChanged)
  Q_PROPERTY(bool expandConsoles READ expandConsoles WRITE setExpandConsoles NOTIFY expandConsolesChanged)
  Q_PROPERTY(int consoleExpandLimit READ consoleExpandLimit WRITE setConsoleExpandLimit NOTIFY
                 consoleExpandLimitChanged)
  Q_PROPERTY(bool preferStandaloneEmulators READ preferStandaloneEmulators WRITE
                 setPreferStandaloneEmulators NOTIFY preferStandaloneEmulatorsChanged)
  // A controller's Home button opens the in-game guide; off, it toggles Game Mode as in 1.15.
  Q_PROPERTY(bool homeButtonOpensGuide READ homeButtonOpensGuide WRITE setHomeButtonOpensGuide
                 NOTIFY homeButtonOpensGuideChanged)
  Q_PROPERTY(bool closeAfterLaunch READ closeAfterLaunch WRITE setCloseAfterLaunch NOTIFY
                 closeAfterLaunchChanged)
  Q_PROPERTY(bool protectRetroArchSaves READ protectRetroArchSaves WRITE setProtectRetroArchSaves NOTIFY protectRetroArchSavesChanged)
  Q_PROPERTY(bool trackPlaySessions READ trackPlaySessions WRITE setTrackPlaySessions NOTIFY
                 trackPlaySessionsChanged)
  Q_PROPERTY(bool pauseUnfocusedSessions READ pauseUnfocusedSessions WRITE
                 setPauseUnfocusedSessions NOTIFY pauseUnfocusedSessionsChanged)
  Q_PROPERTY(bool discordPresence READ discordPresence WRITE setDiscordPresence NOTIFY
                 discordPresenceChanged)
  // Highlights: a replay buffer while a game is in view, and the clips saved from it.
  Q_PROPERTY(bool highlights READ highlights WRITE setHighlights NOTIFY highlightsChanged)
  Q_PROPERTY(int highlightSeconds READ highlightSeconds WRITE setHighlightSeconds NOTIFY highlightsChanged)
  Q_PROPERTY(bool highlightAchievements READ highlightAchievements WRITE setHighlightAchievements NOTIFY
                 highlightsChanged)
  Q_PROPERTY(QVariantList highlightLengths READ highlightLengths CONSTANT)
  Q_PROPERTY(QString highlightFolder READ highlightFolder CONSTANT)
  Q_PROPERTY(bool highlightRecorderInstalled READ highlightRecorderInstalled CONSTANT)
  // Ask: optional AI helper in the in-game guide ("What now?"). Strictly opt-in (off by default).
  Q_PROPERTY(bool ask READ ask WRITE setAsk NOTIFY askChanged)
  Q_PROPERTY(QString askAgentName READ askAgentName NOTIFY askChanged)
  Q_PROPERTY(bool askAgentSupported READ askAgentSupported NOTIFY askChanged)
  Q_PROPERTY(bool askAgentCanLookUp READ askAgentCanLookUp NOTIFY askChanged)
  // Opt-in Omarchy bar status widget (only modifies ~/.config/omarchy/shell.json on user toggle).
  Q_PROPERTY(bool barWidgetAvailable READ barWidgetAvailable NOTIFY barWidgetChanged)
  Q_PROPERTY(bool barWidgetEnabled READ barWidgetEnabled WRITE setBarWidgetEnabled NOTIFY
                 barWidgetChanged)
  // Gaming tools for games Omakade starts itself. Each game can turn either one on or off.
  Q_PROPERTY(bool gameModeByDefault READ gameModeByDefault WRITE setGameModeByDefault NOTIFY
                 gamingToolsChanged)
  Q_PROPERTY(bool mangoHudOverlayByDefault READ mangoHudOverlayByDefault WRITE
                 setMangoHudOverlayByDefault NOTIFY gamingToolsChanged)
  Q_PROPERTY(bool gameModeInstalled READ gameModeInstalled CONSTANT)
  Q_PROPERTY(bool mangoHudInstalled READ mangoHudInstalled CONSTANT)
  Q_PROPERTY(bool gamescopeInstalled READ gamescopeInstalled CONSTANT)
  // How to install a missing tool, empty when all three are installed.
  Q_PROPERTY(QString gamingToolsHint READ gamingToolsHint CONSTANT)
  Q_PROPERTY(bool couchModeEnabled READ couchModeEnabled WRITE setCouchModeEnabled NOTIFY
                 couchModeEnabledChanged)
  Q_PROPERTY(QString couchLibraryView READ couchLibraryView WRITE setCouchLibraryView NOTIFY
                 couchLibraryViewChanged)
  Q_PROPERTY(int coverSize READ coverSize WRITE setCoverSize NOTIFY coverSizeChanged)
  Q_PROPERTY(int couchCoverSize READ couchCoverSize WRITE setCouchCoverSize NOTIFY couchCoverSizeChanged)
  Q_PROPERTY(int librarySortMode READ librarySortMode WRITE setLibrarySortMode NOTIFY
                 librarySortModeChanged)
  Q_PROPERTY(bool sunshineOmakadeApp READ sunshineOmakadeApp WRITE setSunshineOmakadeApp NOTIFY
                 sunshineChanged)
  Q_PROPERTY(bool sunshineGameApps READ sunshineGameApps WRITE setSunshineGameApps NOTIFY
                 sunshineChanged)
  Q_PROPERTY(bool saveSyncEnabled READ saveSyncEnabled WRITE setSaveSyncEnabled NOTIFY
                 saveSyncChanged)
  Q_PROPERTY(QString saveSyncFolder READ saveSyncFolder WRITE setSaveSyncFolder NOTIFY
                 saveSyncChanged)

  Q_PROPERTY(QStringList gogLibraryPaths READ gogLibraryPaths NOTIFY gogLibraryPathsChanged)

public:
  QString statsPeriod() const { return m_statsPeriod; }
  void setStatsPeriod(const QString& value);
  explicit AppSettings(const QString& path = {}, QObject* parent = nullptr);

  [[nodiscard]] QJsonObject backupSettings() const;
  bool applyBackupSettings(const QJsonObject& settings, bool replace);
  // Whether motion is reduced: an explicit choice, or the desktop's setting by default.
  [[nodiscard]] bool reducedMotion() const;
  // Sets an explicit "reduced" or "full" choice.
  void setReducedMotion(bool value);
  // "system" follows the desktop; "reduced" and "full" override it.
  [[nodiscard]] QString motionPreference() const { return m_motionPreference; }
  void setMotionPreference(const QString& value);
  [[nodiscard]] bool systemReducedMotion() const { return m_systemReducedMotion; }
  void setSystemReducedMotion(bool value);
  // Asks Hyprland and GTK whether animations are off. The answers arrive asynchronously.
  void detectSystemReducedMotion();
  // Reads `hyprctl getoption animations:enabled -j`.
  [[nodiscard]] static bool hyprlandAnimationsDisabled(const QByteArray& json);
  // Reads `gsettings get org.gnome.desktop.interface enable-animations`.
  [[nodiscard]] static bool gtkAnimationsDisabled(const QByteArray& output);
  // Desktop text size in percent: one of textSizes(). 0 as the preference follows the system.
  [[nodiscard]] static QList<int> textSizes();
  [[nodiscard]] int textSizePreference() const { return m_textSizePreference; }
  void setTextSizePreference(int value);
  [[nodiscard]] int systemTextSize() const { return m_systemTextSize; }
  void setSystemTextSize(int value);
  [[nodiscard]] int textSize() const;
  // The nearest of textSizes() to a scale factor such as 1.25.
  [[nodiscard]] static int nearestTextSize(double factor);
  // Reads `gsettings get org.gnome.desktop.interface text-scaling-factor`; 0 when unreadable.
  [[nodiscard]] static int gtkTextSize(const QByteArray& output);
  // Asks GTK for its text scaling factor. The answer arrives asynchronously.
  void detectSystemTextSize();
  [[nodiscard]] int artworkCacheLimitMb() const;
  void setArtworkCacheLimitMb(int value);
  bool protonDbEnabled() const { return m_protonDbEnabled; }
  void setProtonDbEnabled(bool value);
  bool protonDbBadges() const { return m_protonDbBadges; }
  void setProtonDbBadges(bool value);
  bool metadataAutoIdentify() const { return m_metadataAutoIdentify; }
  void setMetadataAutoIdentify(bool value);
  [[nodiscard]] QString steamId() const;
  void setSteamId(const QString& value);
  [[nodiscard]] QString igdbClientId() const;
  // The Discord application the Rich Presence is published under. Discord shows the
  // application's own name, so this only selects which one it is, and it is not a
  // secret. Kept so a hand-written id survives a settings save.
  [[nodiscard]] QString discordClientId() const;
  void setDiscordClientId(const QString& value);
  void setIgdbClientId(const QString& value);
  [[nodiscard]] QString retroAchievementsUsername() const;
  void setRetroAchievementsUsername(const QString& value);
  // The Epic account signed in for achievements: its ID and display name, never its tokens,
  // which EpicAccountService keeps in Secret Service. Both empty when no one is signed in.
  [[nodiscard]] QString epicAccountId() const { return m_epicAccountId; }
  [[nodiscard]] QString epicDisplayName() const { return m_epicDisplayName; }
  void setEpicAccount(const QString& accountId, const QString& displayName);
  [[nodiscard]] bool steamEnabled() const;
  void setSteamEnabled(bool value);
  [[nodiscard]] bool lutrisEnabled() const;
  void setLutrisEnabled(bool value);
  [[nodiscard]] bool heroicEnabled() const;
  void setHeroicEnabled(bool value);
  [[nodiscard]] bool gogEnabled() const;
  void setGogEnabled(bool value);
  [[nodiscard]] bool faugusEnabled() const;
  void setFaugusEnabled(bool value);
  [[nodiscard]] bool xodusEnabled() const;
  void setXodusEnabled(bool value);
  [[nodiscard]] bool epicEnabled() const;
  void setEpicEnabled(bool value);
  [[nodiscard]] bool retroArchEnabled() const;
  void setRetroArchEnabled(bool value);
  [[nodiscard]] bool pcsx2Enabled() const;
  [[nodiscard]] bool rpcs3Enabled() const;
  [[nodiscard]] bool ppssppEnabled() const;
  void setPcsx2Enabled(bool value);
  void setRpcs3Enabled(bool value);
  void setPpssppEnabled(bool value);
  [[nodiscard]] bool ryujinxEnabled() const;
  void setRyujinxEnabled(bool value);
  [[nodiscard]] bool shadps4Enabled() const;
  void setShadps4Enabled(bool value);
  [[nodiscard]] bool cemuEnabled() const;
  [[nodiscard]] bool melondsEnabled() const;
  [[nodiscard]] bool xeniaEnabled() const;
  void setMelondsEnabled(bool value);
  void setXeniaEnabled(bool value);
  [[nodiscard]] bool lichiiEnabled() const { return m_lichiiEnabled; }
  void setLichiiEnabled(bool value);
  [[nodiscard]] bool kytyEnabled() const { return m_kytyEnabled; }
  void setKytyEnabled(bool value);
  [[nodiscard]] bool nativePortsEnabled() const { return m_nativePortsEnabled; }
  void setNativePortsEnabled(bool value);
  [[nodiscard]] bool gameVibesEnabled() const { return m_gameVibesEnabled; }
  void setGameVibesEnabled(bool value);
  [[nodiscard]] bool minecraftEnabled() const { return m_minecraftEnabled; }
  void setMinecraftEnabled(bool value);
  [[nodiscard]] bool geforceNowEnabled() const { return m_geforceNowEnabled; }
  void setGeforceNowEnabled(bool value);
  [[nodiscard]] bool xboxCloudEnabled() const { return m_xboxCloudEnabled; }
  void setXboxCloudEnabled(bool value);
  [[nodiscard]] bool bottlesEnabled() const { return m_bottlesEnabled; }
  void setBottlesEnabled(bool value);
  [[nodiscard]] bool itchEnabled() const { return m_itchEnabled; }
  void setItchEnabled(bool value);
  [[nodiscard]] bool scummvmEnabled() const { return m_scummvmEnabled; }
  void setScummvmEnabled(bool value);
  void setCemuEnabled(bool value);
  // True while the user has not written an explicit pcsx2_enabled/ryujinx_enabled key,
  // letting the app enable the source automatically when its emulator is detected.
  [[nodiscard]] bool pcsx2AutoEnabled() const;
  [[nodiscard]] bool rpcs3AutoEnabled() const;
  [[nodiscard]] bool ppssppAutoEnabled() const;
  [[nodiscard]] bool ryujinxAutoEnabled() const;
  [[nodiscard]] bool shadps4AutoEnabled() const;
  [[nodiscard]] bool dolphinEnabled() const;
  void setDolphinEnabled(bool value);
  [[nodiscard]] bool dolphinAutoEnabled() const;
  void setDolphinAutoEnabled(bool value);
  [[nodiscard]] bool cemuAutoEnabled() const;
  [[nodiscard]] bool melondsAutoEnabled() const;
  [[nodiscard]] bool xeniaAutoEnabled() const;
  void setMelondsAutoEnabled(bool value);
  void setXeniaAutoEnabled(bool value);
  [[nodiscard]] bool lichiiAutoEnabled() const { return m_lichiiAuto; }
  void setLichiiAutoEnabled(bool value) { m_lichiiAuto = value; }
  [[nodiscard]] bool kytyAutoEnabled() const { return m_kytyAuto; }
  void setKytyAutoEnabled(bool value) { m_kytyAuto = value; }
  [[nodiscard]] bool nativePortsAutoEnabled() const { return m_nativePortsAuto; }
  void setNativePortsAutoEnabled(bool value) { m_nativePortsAuto = value; }
  [[nodiscard]] bool gameVibesAutoEnabled() const { return m_gameVibesAuto; }
  void setGameVibesAutoEnabled(bool value) { m_gameVibesAuto = value; }
  [[nodiscard]] bool minecraftAutoEnabled() const { return m_minecraftAuto; }
  void setMinecraftAutoEnabled(bool value) { m_minecraftAuto = value; }
  [[nodiscard]] bool geforceNowAutoEnabled() const { return m_geforceNowAuto; }
  void setGeforceNowAutoEnabled(bool value) { m_geforceNowAuto = value; }
  [[nodiscard]] bool xboxCloudAutoEnabled() const { return m_xboxCloudAuto; }
  void setXboxCloudAutoEnabled(bool value) { m_xboxCloudAuto = value; }
  [[nodiscard]] bool bottlesAutoEnabled() const { return m_bottlesAuto; }
  void setBottlesAutoEnabled(bool value) { m_bottlesAuto = value; }
  [[nodiscard]] bool itchAutoEnabled() const { return m_itchAuto; }
  void setItchAutoEnabled(bool value) { m_itchAuto = value; }
  [[nodiscard]] bool scummvmAutoEnabled() const { return m_scummvmAuto; }
  void setScummvmAutoEnabled(bool value) { m_scummvmAuto = value; }
  void setPcsx2AutoEnabled(bool value);
  void setRpcs3AutoEnabled(bool value);
  void setPpssppAutoEnabled(bool value);
  void setRyujinxAutoEnabled(bool value);
  void setShadps4AutoEnabled(bool value);
  void setCemuAutoEnabled(bool value);
  [[nodiscard]] bool consolePortalsEnabled() const;
  void setConsolePortalsEnabled(bool value);
  [[nodiscard]] QStringList romFolders() const;
  void setRomFolders(const QStringList& value);
  Q_INVOKABLE void addRomFolder(const QString& path, const QString& system);
  Q_INVOKABLE void removeRomFolderAt(int index);
  // Explicit card/library overrides; absent entries follow the global view.
  [[nodiscard]] QStringList consoleLayouts() const;
  [[nodiscard]] QStringList cardSystems() const;
  [[nodiscard]] QStringList fixedCardSystems() const;
  [[nodiscard]] QVariantList consoleSystems() const;
  Q_INVOKABLE QString consoleLayout(const QString& system) const;
  // "Super Nintendo" for "snes", for showing a game's system by name.
  Q_INVOKABLE QString consoleName(const QString& system) const;
  Q_INVOKABLE void setConsoleLayout(const QString& system, const QString& layout);
  [[nodiscard]] bool expandConsoles() const;
  void setExpandConsoles(bool value);
  [[nodiscard]] int consoleExpandLimit() const;
  void setConsoleExpandLimit(int value);
  [[nodiscard]] bool preferStandaloneEmulators() const;
  void setPreferStandaloneEmulators(bool value);
  [[nodiscard]] bool homeButtonOpensGuide() const { return m_homeButtonOpensGuide; }
  void setHomeButtonOpensGuide(bool value);
  // Read straight from a config file, for the session service, which has no AppSettings.
  [[nodiscard]] static bool homeButtonOpensGuideAt(const QString& path);
  [[nodiscard]] static QString defaultPath();
  [[nodiscard]] bool battleNetEnabled() const;
  void setBattleNetEnabled(bool value);
  [[nodiscard]] bool rommEnabled() const { return m_rommEnabled; }
  void setRommEnabled(bool value);
  [[nodiscard]] QString rommUrl() const { return m_rommUrl; }
  void setRommUrl(const QString& value);
  [[nodiscard]] QString rommLibraryRoot() const { return m_rommLibraryRoot; }
  void setRommLibraryRoot(const QString& value);
  // True when the user confirmed sending the token over plain HTTP to the current server.
  [[nodiscard]] bool rommHttpApproved() const {
    return !m_rommUrl.isEmpty() && m_rommHttpApprovedUrl == m_rommUrl;
  }
  void setRommHttpApproved(bool value);
  [[nodiscard]] bool closeAfterLaunch() const;
  void setCloseAfterLaunch(bool value);
  // Session recording by omakade-sessiond; the daemon reads the same config key.
  [[nodiscard]] bool trackPlaySessions() const;
  void setTrackPlaySessions(bool value);
  // Stop billing time while the emulator window sits unfocused. Off by default:
  // a game left open in the background is a deliberate way to play on some setups,
  // and couch play can lose focus to a launcher overlay without the game stopping.
  [[nodiscard]] bool pauseUnfocusedSessions() const;
  void setPauseUnfocusedSessions(bool value);
  // Publish the running game to Discord as Rich Presence. Off by default, and it
  // needs a Discord application id to publish under: without one the recorder does
  // nothing. Only the game name and its source are ever published.
  [[nodiscard]] bool discordPresence() const;
  void setDiscordPresence(bool value);
  [[nodiscard]] bool highlights() const { return m_highlights; }
  void setHighlights(bool value);
  [[nodiscard]] int highlightSeconds() const { return m_highlightSeconds; }
  void setHighlightSeconds(int value);
  [[nodiscard]] bool highlightAchievements() const { return m_highlightAchievements; }
  void setHighlightAchievements(bool value);
  [[nodiscard]] static QVariantList highlightLengths();
  [[nodiscard]] static QString highlightFolder();
  [[nodiscard]] static bool highlightRecorderInstalled();
  [[nodiscard]] bool ask() const { return m_ask; }
  void setAsk(bool value);
  [[nodiscard]] QString askAgentName() const;
  [[nodiscard]] bool askAgentSupported() const;
  [[nodiscard]] bool askAgentCanLookUp() const;
  Q_INVOKABLE void refreshAskAgent();
  [[nodiscard]] bool barWidgetAvailable() const;
  [[nodiscard]] bool barWidgetEnabled() const;
  void setBarWidgetEnabled(bool enabled);
  [[nodiscard]] bool gameModeByDefault() const { return m_gameModeByDefault; }
  void setGameModeByDefault(bool value);
  [[nodiscard]] bool mangoHudOverlayByDefault() const { return m_mangoHudOverlayByDefault; }
  void setMangoHudOverlayByDefault(bool value);
  [[nodiscard]] static bool gameModeInstalled();
  [[nodiscard]] static bool mangoHudInstalled();
  [[nodiscard]] static bool gamescopeInstalled();
  [[nodiscard]] static QString gamingToolsHint();
  bool protectRetroArchSaves() const { return m_protectRetroArchSaves; }
  void setProtectRetroArchSaves(bool value);
  [[nodiscard]] bool couchModeEnabled() const;
  void setCouchModeEnabled(bool value);
  [[nodiscard]] QString couchLibraryView() const;
  void setCouchLibraryView(const QString& value);
  // Mirrors LibraryFilterModel::SortMode: 0 title, 1 recently played, 2 playtime, 3 rating,
  // 4 popularity, 5 installed, 6 size.
  int coverSize() const { return m_coverSize; }
  void setCoverSize(int value);
  int couchCoverSize() const { return m_couchCoverSize; }
  void setCouchCoverSize(int value);
  [[nodiscard]] int librarySortMode() const;
  void setLibrarySortMode(int value);
  [[nodiscard]] bool saveSyncEnabled() const { return m_saveSyncEnabled; }
  void setSaveSyncEnabled(bool value);
  [[nodiscard]] QString saveSyncFolder() const { return m_saveSyncFolder; }
  void setSaveSyncFolder(const QString& value);
  [[nodiscard]] bool sunshineOmakadeApp() const;
  void setSunshineOmakadeApp(bool value);
  [[nodiscard]] bool sunshineGameApps() const;
  void setSunshineGameApps(bool value);

  [[nodiscard]] QStringList gogLibraryPaths() const;
  Q_INVOKABLE bool addGogLibraryPath(const QString& path);
  Q_INVOKABLE bool removeGogLibraryPath(const QString& path);
  Q_INVOKABLE QString gogLibraryPathStatus(const QString& path) const;

signals:
  void statsPeriodChanged();
  void saveFailed(const QString& message);
  void gogLibraryPathsChanged();
  void rommConfigurationChanged();
  void reducedMotionChanged();
  void textSizeChanged();
  void artworkCacheLimitMbChanged();
  void protonDbEnabledChanged();
  void protonDbBadgesChanged();
  void metadataAutoIdentifyChanged();
  void steamIdChanged();
  void igdbClientIdChanged();
  void discordClientIdChanged();
  void retroAchievementsUsernameChanged();
  void epicAccountChanged();
  void sourcesChanged();
  void closeAfterLaunchChanged();
  void trackPlaySessionsChanged();
  void pauseUnfocusedSessionsChanged();
  void discordPresenceChanged();
  void highlightsChanged();
  void askChanged();
  void barWidgetChanged();
  void protectRetroArchSavesChanged();
  void saveSyncChanged();
  void couchModeEnabledChanged();
  void couchLibraryViewChanged();
  void librarySortModeChanged();
  void coverSizeChanged();
  void couchCoverSizeChanged();
  void sunshineChanged();
  void consolePortalsEnabledChanged();
  void romFoldersChanged();
  void consoleLayoutsChanged();
  void expandConsolesChanged();
  void consoleExpandLimitChanged();
  void preferStandaloneEmulatorsChanged();
  void gamingToolsChanged();
  void homeButtonOpensGuideChanged();

private:
  QString m_statsPeriod = QStringLiteral("year");
  struct UnloadedSettings {};
  explicit AppSettings(UnloadedSettings) : QObject(nullptr) {}
  void assignBackupSettings(const QJsonObject& settings);
  void load();
  bool save();

  QString m_path;
  QStringList m_gogLibraryPaths;
  bool m_protonDbEnabled = false;
  bool m_protonDbBadges = false;
  bool m_metadataAutoIdentify = true;
  QString m_motionPreference = QStringLiteral("system");
  bool m_systemReducedMotion = false;
  int m_textSizePreference = 0;
  int m_systemTextSize = 100;
  int m_artworkCacheLimitMb = 1024;
  QString m_steamId;
  QString m_igdbClientId;
  QString m_discordClientId;
  QString m_retroAchievementsUsername;
  QString m_epicAccountId;
  QString m_epicDisplayName;
  bool m_steamEnabled = true;
  bool m_lutrisEnabled = true;
  bool m_heroicEnabled = true;
  bool m_gogEnabled = true;
  bool m_faugusEnabled = true;
  bool m_xodusEnabled = true;
  bool m_epicEnabled = true;
  bool m_retroArchEnabled = true;
  bool m_pcsx2Enabled = false;
  bool m_rpcs3Enabled = false;
  bool m_ppssppEnabled = false;
  bool m_ryujinxEnabled = false;
  bool m_shadps4Enabled = false;
  bool m_cemuEnabled = false;
  bool m_melondsEnabled = false;
  bool m_xeniaEnabled = false;
  bool m_pcsx2Auto = true;
  bool m_rpcs3Auto = true;
  bool m_ppssppAuto = true;
  bool m_ryujinxAuto = true;
  bool m_shadps4Auto = true;
  bool m_cemuAuto = true;
  bool m_melondsAuto = true;
  bool m_xeniaAuto = true;
  bool m_lichiiEnabled = false;
  bool m_lichiiAuto = true;
  bool m_kytyEnabled = false;
  bool m_kytyAuto = true;
  bool m_nativePortsEnabled = false;
  bool m_nativePortsAuto = true;
  bool m_gameVibesEnabled = false;
  bool m_gameVibesAuto = true;
  bool m_minecraftEnabled = false;
  bool m_minecraftAuto = true;
  bool m_geforceNowEnabled = false;
  bool m_geforceNowAuto = true;
  bool m_xboxCloudEnabled = false;
  bool m_xboxCloudAuto = true;
  bool m_bottlesEnabled = false;
  bool m_bottlesAuto = true;
  bool m_itchEnabled = false;
  bool m_itchAuto = true;
  bool m_scummvmEnabled = false;
  bool m_scummvmAuto = true;
  bool m_dolphinEnabled = false;
  bool m_dolphinAuto = true;
  bool m_consolePortalsEnabled = true;
  QStringList m_romFolders;
  QStringList m_consoleLayouts;  // "system=card" or "system=library"
  bool m_expandConsoles = false;
  int m_consoleExpandLimit = 200;
  bool m_preferStandaloneEmulators = false;
  bool m_gameModeByDefault = false;
  bool m_mangoHudOverlayByDefault = false;
  bool m_homeButtonOpensGuide = true;
  bool m_battleNetEnabled = true;
  bool m_rommEnabled = false;
  QString m_rommUrl;
  QString m_rommLibraryRoot;
  QString m_rommHttpApprovedUrl;
  bool m_closeAfterLaunch = false;
  bool m_trackPlaySessions = true;
  bool m_pauseUnfocusedSessions = false;
  bool m_discordPresence = false;
  bool m_highlights = false;
  int m_highlightSeconds = 30;
  bool m_highlightAchievements = true;
  bool m_ask = false;
  bool m_protectRetroArchSaves = true;
  bool m_couchModeEnabled = false;
  QString m_couchLibraryView = QStringLiteral("detail");
  int m_librarySortMode = 0;
  int m_coverSize = 100;
  int m_couchCoverSize = 100;
  bool m_sunshineOmakadeApp = false;
  bool m_sunshineGameApps = false;
  bool m_saveSyncEnabled = false;
  QString m_saveSyncFolder;
};
