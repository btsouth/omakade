#pragma once

#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QVariantList>

#include <functional>

// Machine-local first-run Gaming Setup state and curated Omarchy gaming installer launcher.
// Never stored in personal library backups, never executes arbitrary commands, and hides
// x86-only or unavailable installers following Omarchy's own menu rules.
class OmarchyGamingSetup final : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool onOmarchy READ onOmarchy CONSTANT)
  Q_PROPERTY(bool showBanner READ showBanner NOTIFY stateChanged)
  Q_PROPERTY(bool panelOpen READ panelOpen NOTIFY stateChanged)
  Q_PROPERTY(bool gamemodeInstalled READ gamemodeInstalled NOTIFY statusChanged)
  Q_PROPERTY(bool mangohudInstalled READ mangohudInstalled NOTIFY statusChanged)
  Q_PROPERTY(bool gamescopeInstalled READ gamescopeInstalled NOTIFY statusChanged)
  Q_PROPERTY(bool recorderInstalled READ recorderInstalled NOTIFY statusChanged)
  Q_PROPERTY(bool xboxDriverInstalled READ xboxDriverInstalled NOTIFY statusChanged)
  Q_PROPERTY(QVariantList installers READ installers NOTIFY statusChanged)
  Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)

public:
  struct Environment {
    bool onOmarchy = false;
    bool freshInstall = false;
    bool allowBanner = true;
    bool isX86 = true;
    QString statePath;
    QString omarchyPath;
    QString pacmanLocalDir = QStringLiteral("/var/lib/pacman/local");
    QString homeDir;
    std::function<QString(const QString&)> findExecutable;
    std::function<bool(const QString&, const QStringList&, const QProcessEnvironment&)> startDetached;
    std::function<void()> onRefreshHighlights;
  };

  struct InstallerSpec {
    const char* id;
    const char* label;
    const char* description;
    const char* script;
    const char* sideEffect;
    bool x86Only;
    bool needsSudo;
  };

  explicit OmarchyGamingSetup(Environment environment, QObject* parent = nullptr);

  [[nodiscard]] static Environment defaultEnvironment(bool onOmarchy, bool freshInstall,
                                                      bool allowBanner, const QString& stateRoot,
                                                      const QString& omarchyPath,
                                                      std::function<void()> onRefreshHighlights = {});

  [[nodiscard]] bool onOmarchy() const { return m_env.onOmarchy; }
  [[nodiscard]] bool showBanner() const {
    return m_env.allowBanner && m_env.freshInstall && !m_dismissed;
  }
  [[nodiscard]] bool panelOpen() const { return m_panelOpen; }
  [[nodiscard]] bool gamemodeInstalled() const { return m_gamemodeInstalled; }
  [[nodiscard]] bool mangohudInstalled() const { return m_mangohudInstalled; }
  [[nodiscard]] bool gamescopeInstalled() const { return m_gamescopeInstalled; }
  [[nodiscard]] bool recorderInstalled() const { return m_recorderInstalled; }
  [[nodiscard]] bool xboxDriverInstalled() const { return m_xboxDriverInstalled; }
  [[nodiscard]] QVariantList installers() const { return m_installers; }
  [[nodiscard]] QString statusMessage() const { return m_statusMessage; }

  Q_INVOKABLE void refresh();
  Q_INVOKABLE void openPanel();
  Q_INVOKABLE void closePanel();
  Q_INVOKABLE void dismissBanner();
  Q_INVOKABLE bool launchInstaller(const QString& id);

  [[nodiscard]] static bool packageInstalled(const QString& pacmanLocalDir, const QString& pkgName);
  [[nodiscard]] static bool isValidInstallerId(const QString& id);

signals:
  void stateChanged();
  void statusChanged();

private:
  void loadState();
  void saveDismissed();
  [[nodiscard]] QString resolveOmarchyScript(const QString& scriptName) const;
  [[nodiscard]] bool installerInstalled(const QString& id) const;

  Environment m_env;
  bool m_dismissed = false;
  bool m_panelOpen = false;
  bool m_gamemodeInstalled = false;
  bool m_mangohudInstalled = false;
  bool m_gamescopeInstalled = false;
  bool m_recorderInstalled = false;
  bool m_xboxDriverInstalled = false;
  QVariantList m_installers;
  QString m_statusMessage;
};
