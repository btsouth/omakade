#include "app/OmarchyGamingSetup.h"

#include "highlights/ReplayBuffer.h"
#include "launch/GamingTools.h"
#include "tracking/PrivateStorage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <array>

namespace {

constexpr std::array<OmarchyGamingSetup::InstallerSpec, 8> kInstallers{{
    {"gaming-tools",
     "Gaming Tools",
     "MangoHud, Gamescope, and Feral GameMode",
     "omarchy-install-gaming-tools",
     "Adds your user to the gamemode group (log out and back in for full priority boosts). "
     "gpu-screen-recorder for Highlights is separate.",
     false,
     true},
    {"xbox-controllers",
     "Xbox Controllers",
     "Bluetooth driver (xpadneo) and pairing privacy",
     "omarchy-install-gaming-xbox-controllers",
     "Installs xpadneo and configures Bluetooth privacy; may require a reboot after a kernel update.",
     false,
     true},
    {"steam",
     "Steam",
     "Steam client and 32-bit Vulkan drivers",
     "omarchy-install-gaming-steam",
     "Installs 32-bit GPU drivers and launches Steam.",
     false,
     true},
    {"epic",
     "Epic Games",
     "Native Epic Games Launcher preview",
     "omarchy-install-gaming-epic",
     "Installs epic-games-launcher-bin and configures quit on window close.",
     true,
     true},
    {"retroarch",
     "RetroArch",
     "RetroArch with libretro cores and ~/Games/roms",
     "omarchy-install-gaming-retroarch",
     "Writes Omarchy defaults (Sunset Grid RGUI, CRT shader, ~/Games/roms) into retroarch.cfg.",
     false,
     true},
    {"heroic",
     "Heroic Launcher",
     "Epic, GOG, and Amazon Prime Gaming",
     "omarchy-install-gaming-heroic",
     "Installs heroic-games-launcher-bin and 32-bit GPU drivers.",
     true,
     true},
    {"lutris",
     "Lutris",
     "Wine + DXVK launcher for Windows games",
     "omarchy-install-gaming-lutris",
     "Installs Lutris, umu-launcher, Wine staging, and winetricks.",
     true,
     true},
    {"battlenet",
     "Battle.net",
     "Standalone Battle.net via umu-launcher + GE-Proton",
     "omarchy-install-gaming-battlenet",
     "Installs into ~/Games/battlenet; if a partial prefix exists, it asks before wiping it.",
     true,
     true},
}};

bool hostIsX86() {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  return true;
#else
  return false;
#endif
}

bool matchPacmanEntry(const QString& entry, const QString& pkgName) {
  // Arch local db entries are "<pkgname>-<pkgver>-<pkgrel>". Strip the last two '-' segments.
  const qsizetype relDash = entry.lastIndexOf(QLatin1Char('-'));
  if (relDash <= 0) return false;
  const qsizetype verDash = entry.lastIndexOf(QLatin1Char('-'), relDash - 1);
  if (verDash <= 0) return false;
  return entry.left(verDash) == pkgName;
}

const OmarchyGamingSetup::InstallerSpec* findSpec(const QString& id) {
  for (const auto& spec : kInstallers) {
    if (id == QLatin1String(spec.id)) return &spec;
  }
  return nullptr;
}

} // namespace

OmarchyGamingSetup::OmarchyGamingSetup(Environment environment, QObject* parent)
    : QObject(parent), m_env(std::move(environment)) {
  if (m_env.homeDir.isEmpty()) m_env.homeDir = QDir::homePath();
  if (!m_env.findExecutable) {
    m_env.findExecutable = [](const QString& name) { return QStandardPaths::findExecutable(name); };
  }
  if (!m_env.startDetached) {
    m_env.startDetached = [](const QString& program, const QStringList& args,
                             const QProcessEnvironment& env) {
      QProcess process;
      process.setProgram(program);
      process.setArguments(args);
      process.setProcessEnvironment(env);
      return process.startDetached();
    };
  }
  loadState();
  refresh();
}

OmarchyGamingSetup::Environment
OmarchyGamingSetup::defaultEnvironment(bool onOmarchy, bool freshInstall, bool allowBanner,
                                       const QString& stateRoot, const QString& omarchyPath,
                                       std::function<void()> onRefreshHighlights) {
  Environment env;
  env.onOmarchy = onOmarchy;
  env.freshInstall = freshInstall;
  env.allowBanner = allowBanner;
  env.isX86 = hostIsX86();
  env.statePath = stateRoot.isEmpty() ? QString{}
                                      : stateRoot + QStringLiteral("/omakade/gaming-setup.json");
  env.omarchyPath = omarchyPath.isEmpty() ? QStringLiteral("/usr/share/omarchy") : omarchyPath;
  env.homeDir = QDir::homePath();
  env.onRefreshHighlights = std::move(onRefreshHighlights);
  return env;
}

bool OmarchyGamingSetup::packageInstalled(const QString& pacmanLocalDir, const QString& pkgName) {
  if (pacmanLocalDir.isEmpty() || pkgName.isEmpty()) return false;
  const QDir dir(pacmanLocalDir);
  if (!dir.exists()) return false;
  const QStringList candidates =
      dir.entryList({pkgName + QStringLiteral("-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString& entry : candidates) {
    if (matchPacmanEntry(entry, pkgName)) return true;
  }
  return false;
}

bool OmarchyGamingSetup::isValidInstallerId(const QString& id) { return findSpec(id) != nullptr; }

void OmarchyGamingSetup::loadState() {
  m_dismissed = false;
  if (m_env.statePath.isEmpty()) return;
  QFile file(m_env.statePath);
  if (!file.open(QIODevice::ReadOnly)) return;
  const QJsonDocument doc = QJsonDocument::fromJson(file.read(16 * 1024));
  if (doc.isObject()) {
    m_dismissed = doc.object().value(QStringLiteral("dismissed")).toBool(false);
  }
}

void OmarchyGamingSetup::saveDismissed() {
  if (m_env.statePath.isEmpty()) return;
  const QString dirPath = QFileInfo(m_env.statePath).absolutePath();
  if (!PrivateStorage::makeDirectory(dirPath)) return;
  QSaveFile file(m_env.statePath);
  if (!file.open(QIODevice::WriteOnly)) return;
  file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  const QByteArray payload =
      QJsonDocument(QJsonObject{{QStringLiteral("version"), 1},
                                {QStringLiteral("dismissed"), m_dismissed}})
          .toJson(QJsonDocument::Compact);
  if (file.write(payload) != payload.size()) {
    file.cancelWriting();
    return;
  }
  if (file.commit()) PrivateStorage::restrictFile(m_env.statePath);
}

QString OmarchyGamingSetup::resolveOmarchyScript(const QString& scriptName) const {
  if (scriptName.isEmpty() || scriptName.contains(QLatin1Char('/'))) return {};
  if (!m_env.omarchyPath.isEmpty()) {
    const QString direct = m_env.omarchyPath + QStringLiteral("/bin/") + scriptName;
    if (QFileInfo(direct).isExecutable()) return direct;
  }
  return m_env.findExecutable ? m_env.findExecutable(scriptName) : QString{};
}

bool OmarchyGamingSetup::installerInstalled(const QString& id) const {
  const auto hasPkg = [&](const char* pkg) {
    return packageInstalled(m_env.pacmanLocalDir, QLatin1String(pkg));
  };
  if (id == QLatin1String("gaming-tools")) {
    const bool base = m_gamemodeInstalled && m_mangohudInstalled && m_gamescopeInstalled;
    if (!base) return false;
    if (!m_env.isX86) return true;
    return !QFileInfo::exists(m_env.pacmanLocalDir) ||
           (hasPkg("lib32-mangohud") && hasPkg("lib32-gamemode"));
  }
  if (id == QLatin1String("xbox-controllers")) return m_xboxDriverInstalled;
  if (id == QLatin1String("steam")) {
    return hasPkg("steam") || !m_env.findExecutable(QStringLiteral("steam")).isEmpty();
  }
  if (id == QLatin1String("epic")) return hasPkg("epic-games-launcher-bin");
  if (id == QLatin1String("retroarch")) {
    return hasPkg("retroarch") || !m_env.findExecutable(QStringLiteral("retroarch")).isEmpty();
  }
  if (id == QLatin1String("heroic")) {
    return hasPkg("heroic-games-launcher-bin") ||
           !m_env.findExecutable(QStringLiteral("heroic")).isEmpty();
  }
  if (id == QLatin1String("lutris")) {
    return hasPkg("lutris") || !m_env.findExecutable(QStringLiteral("lutris")).isEmpty();
  }
  if (id == QLatin1String("battlenet")) {
    return QFileInfo(m_env.homeDir + QStringLiteral("/Games/battlenet")).isDir();
  }
  return false;
}

void OmarchyGamingSetup::refresh() {
  const auto hasExec = [&](const char* name) {
    return m_env.findExecutable && !m_env.findExecutable(QLatin1String(name)).isEmpty();
  };
  m_gamemodeInstalled = hasExec("gamemoderun");
  m_mangohudInstalled = hasExec("mangohud");
  m_gamescopeInstalled = hasExec("gamescope");
  m_recorderInstalled = hasExec("gpu-screen-recorder") || !ReplayBuffer::findRecorder().isEmpty();
  m_xboxDriverInstalled =
      packageInstalled(m_env.pacmanLocalDir, QStringLiteral("xpadneo")) ||
      packageInstalled(m_env.pacmanLocalDir, QStringLiteral("xpadneo-dkms")) ||
      packageInstalled(m_env.pacmanLocalDir, QStringLiteral("linux-omarchy-xpadneo"));

  QVariantList list;
  if (m_env.onOmarchy) {
    const QString terminalLauncher =
        resolveOmarchyScript(QStringLiteral("omarchy-launch-floating-terminal-with-presentation"));
    for (const auto& spec : kInstallers) {
      if (spec.x86Only && !m_env.isX86) continue;
      const QString id = QLatin1String(spec.id);
      const QString scriptPath = resolveOmarchyScript(QLatin1String(spec.script));
      if (scriptPath.isEmpty()) continue;
      list.append(QVariantMap{
          {QStringLiteral("id"), id},
          {QStringLiteral("label"), QLatin1String(spec.label)},
          {QStringLiteral("description"), QLatin1String(spec.description)},
          {QStringLiteral("sideEffect"), QLatin1String(spec.sideEffect)},
          {QStringLiteral("installed"), installerInstalled(id)},
          {QStringLiteral("available"), !terminalLauncher.isEmpty()},
          {QStringLiteral("needsSudo"), spec.needsSudo},
      });
    }
  }
  m_installers = list;
  if (m_env.onRefreshHighlights) m_env.onRefreshHighlights();
  emit statusChanged();
}

void OmarchyGamingSetup::openPanel() {
  refresh();
  if (m_panelOpen) return;
  m_panelOpen = true;
  emit stateChanged();
}

void OmarchyGamingSetup::closePanel() {
  if (!m_panelOpen) return;
  m_panelOpen = false;
  emit stateChanged();
}

void OmarchyGamingSetup::dismissBanner() {
  if (m_dismissed) return;
  m_dismissed = true;
  saveDismissed();
  emit stateChanged();
}

bool OmarchyGamingSetup::launchInstaller(const QString& id) {
  if (!m_env.onOmarchy) {
    m_statusMessage = QStringLiteral("Omarchy installers are only available on Omarchy.");
    emit statusChanged();
    return false;
  }
  const InstallerSpec* spec = findSpec(id);
  if (spec == nullptr || (spec->x86Only && !m_env.isX86)) {
    m_statusMessage = QStringLiteral("Unknown or unsupported installer.");
    emit statusChanged();
    return false;
  }
  const QString terminalLauncher =
      resolveOmarchyScript(QStringLiteral("omarchy-launch-floating-terminal-with-presentation"));
  const QString scriptPath = resolveOmarchyScript(QLatin1String(spec->script));
  if (terminalLauncher.isEmpty() || scriptPath.isEmpty()) {
    m_statusMessage =
        QStringLiteral("Could not find %1 on this system.").arg(QLatin1String(spec->script));
    emit statusChanged();
    return false;
  }

  QProcessEnvironment childEnv = QProcessEnvironment::systemEnvironment();
  if (childEnv.value(QStringLiteral("OMARCHY_PATH")).isEmpty() && !m_env.omarchyPath.isEmpty()) {
    childEnv.insert(QStringLiteral("OMARCHY_PATH"), m_env.omarchyPath);
  }
  const bool started = m_env.startDetached(terminalLauncher, {scriptPath}, childEnv);
  if (!started) {
    m_statusMessage =
        QStringLiteral("Could not open the installer terminal for %1.").arg(QLatin1String(spec->label));
    emit statusChanged();
    return false;
  }

  m_statusMessage = QStringLiteral("Opened %1 installer in a terminal. Click Refresh when it finishes.")
                        .arg(QLatin1String(spec->label));
  emit statusChanged();
  return true;
}
