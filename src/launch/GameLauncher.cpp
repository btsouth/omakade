#include "launch/GameLauncher.h"
#include "launch/GamingTools.h"
#include "sources/epic/EpicLauncherScanner.h"
#include "sources/xodus/XodusScanner.h"
#include "tracking/EpicGames.h"
#include "tracking/HyprlandEval.h"
#include "launch/RetroArchHome.h"
#include "saves/SaveBackups.h"
#include "library/ManualGameModel.h"

#include "launch/SteamLauncher.h"
#include "library/ConsoleCatalog.h"
#include "sources/FlatpakInstall.h"
#include "sources/battlenet/BattleNetScanner.h"
#include "sources/desktop/DesktopEntry.h"
#include "sources/heroic/HeroicScanner.h"
#include "sources/vibes/GameVibesScanner.h"
#include "sources/xboxcloud/XboxCloudScanner.h"
#include "tracking/WindowSession.h"
#include <QJsonDocument>
#include <QJsonObject>

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDateTime>
#include <QScopeGuard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include "guide/GuideActions.h"
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QUuid>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrlQuery>

namespace {
bool validLutrisId(const QString& id) {
  static const QRegularExpression digits(QStringLiteral("^[1-9][0-9]*$"));
  return digits.match(id).hasMatch();
}

bool validPcsx2Id(const QString& id) {
  // PCSX2 boots a disc image path; accept any non-empty path: key
  // (existence is checked at launch time), like RetroArch.
  static const QRegularExpression serial(
      QStringLiteral("^[A-Za-z]{4}-[0-9A-Za-z]{5}$"));
  if (serial.match(id).hasMatch()) {
    return true;
  }
  return id.startsWith(QStringLiteral("path:")) && id.size() > 5;
}

bool validRpcs3TitleId(const QString& id) {
  static const QRegularExpression titleId(QStringLiteral("^[A-Za-z]{4}[0-9]{5}$"));
  return titleId.match(id.trimmed()).hasMatch();
}

bool validLaunchPath(const QString& path, const QStringList& suffixes, bool allowDirectory) {
  if (path.isEmpty() || path.size() > 4096 || path.contains(QChar::Null)) {
    return false;
  }
  if (allowDirectory && QFileInfo(path).isDir()) {
    return path.startsWith(QLatin1Char('/'));
  }
  const QString suffix = QFileInfo(path).suffix();
  for (const QString& allowed : suffixes) {
    if (suffix.compare(allowed, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }
  return false;
}

bool validRpcs3Path(const QString& path) {
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  return validLaunchPath(target,
                         {QStringLiteral("iso"), QStringLiteral("pkg"), QStringLiteral("self"),
                          QStringLiteral("elf"), QStringLiteral("bin")},
                         true);
}

bool validPspPath(const QString& path) {
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  return validLaunchPath(target,
                         {QStringLiteral("iso"), QStringLiteral("cso"), QStringLiteral("chd"),
                          QStringLiteral("pbp"), QStringLiteral("elf")},
                         false);
}

bool validShadps4Path(const QString& id) {
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  if (path.endsWith(QStringLiteral("/eboot.bin"), Qt::CaseInsensitive) ||
      QFileInfo(path).fileName().compare(QStringLiteral("eboot.bin"), Qt::CaseInsensitive) == 0) {
    return path.size() <= 4096 && !path.contains(QChar::Null) && path.startsWith(QLatin1Char('/'));
  }
  return validLaunchPath(path, {QStringLiteral("bin"), QStringLiteral("elf")}, true);
}

bool validDolphinPath(const QString& id) {
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  return path.startsWith(QLatin1Char('/')) &&
         validLaunchPath(path,
                         {QStringLiteral("rvz"), QStringLiteral("wia"), QStringLiteral("iso"),
                          QStringLiteral("gcm"), QStringLiteral("gcz"), QStringLiteral("wbfs"),
                          QStringLiteral("ciso"), QStringLiteral("dol"), QStringLiteral("elf")},
                         false);
}

bool validCemuPath(const QString& id) {
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  return validLaunchPath(path,
                         {QStringLiteral("wud"), QStringLiteral("wux"), QStringLiteral("wua"),
                          QStringLiteral("iso"), QStringLiteral("rpx")},
                         true);
}

bool validMelondsPath(const QString& id) {
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  return validLaunchPath(path,
                         {QStringLiteral("nds"), QStringLiteral("srl"), QStringLiteral("dsi"),
                          QStringLiteral("ids")},
                         false);
}

bool validXeniaPath(const QString& id) {
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  return validLaunchPath(path,
                         {QStringLiteral("iso"), QStringLiteral("xex"), QStringLiteral("zar")},
                         false);
}

bool validLichiiPath(const QString& id) {
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  return validLaunchPath(path,
                         {QStringLiteral("nup"), QStringLiteral("nsp"), QStringLiteral("xci"),
                          QStringLiteral("nsz"), QStringLiteral("xcz"), QStringLiteral("nro")},
                         false);
}

bool validRyujinxId(const QString& id) {
  // Ryujinx launches a ROM file path; title ids are display metadata only.
  // QProcess passes this as one argument without a shell, so ordinary filename punctuation is
  // safe. Validate the actual invariant instead: a bounded, non-empty path with a ROM suffix.
  const QString path = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  if (path.isEmpty() || path.size() > 4096 || path.contains(QChar::Null)) {
    return false;
  }
  const QString suffix = QFileInfo(path).suffix();
  return suffix.compare(QStringLiteral("xci"), Qt::CaseInsensitive) == 0 ||
         suffix.compare(QStringLiteral("nsp"), Qt::CaseInsensitive) == 0 ||
         suffix.compare(QStringLiteral("nro"), Qt::CaseInsensitive) == 0;
}

bool validHeroicTarget(const QString& id, const QString& runner) {
  static const QRegularExpression appId(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,255}$"));
  return appId.match(id).hasMatch() &&
         (runner == QStringLiteral("legendary") || runner == QStringLiteral("gog") ||
          runner == QStringLiteral("nile") || runner == QStringLiteral("sideload"));
}

bool validGogId(const QString& id) {
  static const QRegularExpression appId(QStringLiteral("^[0-9]{1,20}$"));
  return appId.match(id).hasMatch();
}

bool validFaugusId(const QString& id) {
  static const QRegularExpression gameId(
      QStringLiteral("^[\\p{L}\\p{N}_-][\\p{L}\\p{N}_.-]{0,254}$"),
      QRegularExpression::UseUnicodePropertiesOption);
  return gameId.match(id).hasMatch();
}

qsizetype retroArchArchiveSeparator(const QString& path) {
  // A real filename can contain '#'; only interpret archive-entry syntax otherwise.
  if (QFileInfo::exists(path)) return -1;
  for (qsizetype marker = path.indexOf(QLatin1Char('#')); marker > 0;
       marker = path.indexOf(QLatin1Char('#'), marker + 1)) {
    const QString suffix = QFileInfo(path.left(marker)).suffix();
    if (suffix.compare(QStringLiteral("zip"), Qt::CaseInsensitive) == 0 ||
        suffix.compare(QStringLiteral("7z"), Qt::CaseInsensitive) == 0)
      return marker;
  }
  return -1;
}

bool installedTargetExists(const QString& path, bool allowArchiveEntry) {
  if (QFileInfo::exists(path)) return true;
  if (!allowArchiveEntry) return false;
  const qsizetype marker = retroArchArchiveSeparator(path);
  if (marker < 0 || marker + 1 == path.size()) return false;
  const QFileInfo archive(path.left(marker));
  return archive.isFile() && archive.isReadable();
}

bool validBattleNetId(const QString& id) {
  static const QRegularExpression product(
      QStringLiteral("^[A-Za-z][A-Za-z0-9._-]{0,63}(@[a-f0-9]{8})?$"));
  return product.match(id).hasMatch();
}

bool validBattleNetPrefix(const QString& prefix) {
  const QString cleaned = QDir::cleanPath(prefix);
  return cleaned.startsWith(QLatin1Char('/')) && !cleaned.contains(QStringLiteral("/../")) &&
         !cleaned.contains(QChar::Null);
}

QString battleNetExecutable(const QString& prefix) {
  const QStringList candidates = {
      prefix + QStringLiteral("/drive_c/Program Files (x86)/Battle.net/Battle.net.exe"),
      prefix + QStringLiteral("/drive_c/Program Files/Battle.net/Battle.net.exe"),
      prefix + QStringLiteral("/drive_c/Program Files (x86)/Battle.net/Battle.net Launcher.exe"),
      prefix + QStringLiteral("/drive_c/Program Files/Battle.net/Battle.net Launcher.exe")};
  for (const QString& candidate : candidates) {
    if (QFileInfo(candidate).isFile()) {
      return candidate;
    }
  }
  return candidates.constFirst();
}

QString wineExecutable() {
  const QString wine = QStandardPaths::findExecutable(QStringLiteral("wine"));
  return wine.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("wine64")) : wine;
}

QString installedRyujinxFlatpakId() {
  for (const QString& appId : {QStringLiteral("io.github.ryubing.Ryujinx"),
                               QStringLiteral("org.ryujinx.Ryujinx")}) {
    if (flatpakAppInstalled(appId)) {
      return appId;
    }
  }
  return {};
}

QString bottlesBottleName(const QString& prefix) {
  QFile file(prefix + QStringLiteral("/bottle.yml"));
  if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    static const QRegularExpression name(
        QStringLiteral("(?m)^Name:\\s*[\"']?([^\"'\\n]+?)[\"']?\\s*$"));
    const QRegularExpressionMatch match = name.match(QString::fromUtf8(file.readAll()));
    if (match.hasMatch()) {
      const QString value = match.captured(1).trimmed();
      if (!value.isEmpty()) {
        return value;
      }
    }
  }
  return QFileInfo(prefix).fileName();
}

bool readableCore(const QString& path) {
  const QFileInfo file(path);
  return file.isFile() && file.isReadable();
}

QString findRetroArchCore(const QStringList& coreNames) {
  const QString home = QDir::homePath();
  const QStringList directories = {
      home + QStringLiteral("/.config/retroarch/cores"),
      home + QStringLiteral("/.var/app/org.libretro.RetroArch/config/retroarch/cores"),
      QStringLiteral("/usr/lib/libretro"),
      QStringLiteral("/usr/lib64/libretro"),
  };
  for (const QString& coreName : coreNames) {
    for (const QString& directory : directories) {
      const QString path = directory + QLatin1Char('/') + coreName + QStringLiteral(".so");
      if (readableCore(path)) {
        return path;
      }
    }
  }
  return {};
}

QString findStandalone(const QStringList& executables) {
  for (const QString& executable : executables) {
    const QString path = QStandardPaths::findExecutable(executable);
    if (!path.isEmpty()) {
      return executable;
    }
  }
  return {};
}

QString romFileName(const QString& contentPath) {
  const qsizetype archive = retroArchArchiveSeparator(contentPath);
  return archive >= 0 ? contentPath.mid(archive + 1) : contentPath;
}

} // namespace

QString GameLauncher::cartridgeSystem(const QString& contentPath, const QString& system) {
  if (!system.trimmed().isEmpty()) {
    const auto* console = ConsoleCatalog::find(system);
    return console ? console->id : QString{};
  }
  const QString suffix = QFileInfo(romFileName(contentPath)).suffix();
  QString found;
  for (const auto& console : ConsoleCatalog::all()) {
    if (!console.extensions.contains(suffix, Qt::CaseInsensitive)) continue;
    if (!found.isEmpty() && found != console.id) return {};
    found = console.id;
  }
  return found;
}

GameLauncher::GameLauncher(QObject* parent) : QObject(parent) {
  m_trackTimer.setInterval(1000);
  connect(&m_trackTimer, &QTimer::timeout, this, &GameLauncher::pollTrackedProcesses);
  m_windowTimer.setInterval(1000);
  connect(&m_windowTimer, &QTimer::timeout, this, &GameLauncher::pollWindowSessions);
  m_monitorsReader = [] {
    QByteArray monitors;
    return HyprlandEval::command({"-j", "monitors"}, &monitors) ? monitors : QByteArray{};
  };
}

namespace {

// Start time of a process in clock ticks since boot, from /proc/<pid>/stat, or -1 when the
// process is gone or already a zombie. Pairing the pid with its start time guards against the
// pid being recycled by an unrelated process while we poll.
qint64 processStartTime(qint64 pid) {
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  if (!stat.open(QIODevice::ReadOnly)) {
    return -1;
  }
  const QByteArray contents = stat.readAll();
  const qsizetype commEnd = contents.lastIndexOf(')');
  if (commEnd < 0) {
    return -1;
  }
  // Fields after the command name: state is the first, start time the twentieth.
  const QList<QByteArray> fields = contents.mid(commEnd + 2).simplified().split(' ');
  if (fields.size() < 20) {
    return -1;
  }
  const char state = fields.at(0).isEmpty() ? '?' : fields.at(0).at(0);
  if (state == 'Z' || state == 'X') {
    return -1;
  }
  bool okay = false;
  const qint64 startTime = fields.at(19).toLongLong(&okay);
  return okay ? startTime : -1;
}

QString mangoDirectory() {
  return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
         QStringLiteral("/guide-mangohud");
}

// The MangoHud settings one launch wrote, named after the control socket it recorded, and
// the Gamescope stats file it named.
void removeMangoConfig(const QVariantMap& identity) {
  const QFileInfo stats(identity.value(QStringLiteral("gamescopeStats")).toString());
  if (stats.fileName().startsWith(QStringLiteral("omakade-")) &&
      QDir::cleanPath(stats.absolutePath()) == QDir::cleanPath(GamingTools::statsDirectory()))
    QFile::remove(stats.absoluteFilePath());
  const QString socket = identity.value(QStringLiteral("mangoSocket")).toString();
  if (!socket.startsWith(QStringLiteral("omakade-")) || socket.contains(QLatin1Char('/'))) return;
  QFile::remove(mangoDirectory() + QLatin1Char('/') + socket + QStringLiteral(".conf"));
}

// Readies a game's log for this launch: cuts it if it grew too large, keeps it private and
// marks where this run's output begins. Empty when the log cannot be written.
QString prepareLaunchLog(const QString& source, const QString& appId, const LaunchCommand& command) {
  const QString directory = GameLauncher::launchLogDirectory();
  if (!QDir().mkpath(directory)) return {};
  QFile::setPermissions(directory, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  const QString path = GameLauncher::launchLogPath(source, appId);
  GameLauncher::trimLaunchLog(path);
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return {};
  file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
  static const QRegularExpression space(QStringLiteral("\\s"));
  QStringList words{command.program};
  words.append(command.arguments);
  for (QString& word : words) {
    if (word.isEmpty() || word.contains(space)) word = QLatin1Char('"') + word + QLatin1Char('"');
  }
  const QByteArray header = "\n--- " +
                            QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8() +
                            " Omakade started: " + words.join(QLatin1Char(' ')).toUtf8() + " ---\n";
  return file.write(header) == header.size() ? path : QString{};
}

QVariantMap earlyExitGame(const QVariantMap& identity, const QString& logPath) {
  QVariantMap game{{QStringLiteral("source"), identity.value(QStringLiteral("source"))},
                   {QStringLiteral("appId"), identity.value(QStringLiteral("appId"))},
                   {QStringLiteral("path"), identity.value(QStringLiteral("path"))}};
  if (!logPath.isEmpty()) game.insert(QStringLiteral("logPath"), logPath);
  return game;
}

// True while a process is left in the session a launch started. A launch whose early exit
// is watched starts as a session leader, so the game a wrapper script started, or a
// launcher it handed off to, keeps that session after the wrapper exits.
QSet<qint64> sessionsWithProcesses(QSet<qint64> sessions) {
  QSet<qint64> active;
  if (sessions.isEmpty()) return active;
  const QStringList processes =
      QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString& pid : processes) {
    if (pid.isEmpty() || !pid.front().isDigit()) continue;
    QFile stat(QStringLiteral("/proc/") + pid + QStringLiteral("/stat"));
    if (!stat.open(QIODevice::ReadOnly)) continue;
    const QByteArray contents = stat.readAll();
    const qsizetype commEnd = contents.lastIndexOf(')');
    if (commEnd < 0) continue;
    // Fields after the command name: state, parent, process group, session.
    const QList<QByteArray> fields = contents.mid(commEnd + 2).simplified().split(' ');
    if (fields.size() < 4) continue;
    const char state = fields.at(0).isEmpty() ? '?' : fields.at(0).at(0);
    if (state == 'Z' || state == 'X') continue;
    const qint64 session = fields.at(3).toLongLong();
    if (sessions.remove(session)) {
      active.insert(session);
      if (sessions.isEmpty()) break;
    }
  }
  return active;
}

// A manual game, Kyty game or port runs whatever its entry names. A program given no link
// is the game itself. A script, a wrapper that starts another program such as env or
// flatpak, or a program given a link such as steam://, may only hand the game to a
// launcher that is already open and exit, so its exit says nothing.
bool runsTheGameItself(const LaunchCommand& command) {
  const QString program = QDir::isAbsolutePath(command.program)
                              ? command.program
                              : QStandardPaths::findExecutable(command.program);
  QFile file(program);
  if (program.isEmpty() || !file.open(QIODevice::ReadOnly) ||
      file.read(4) != QByteArrayLiteral("\x7f" "ELF"))
    return false;
  static const QRegularExpression wrapper(QStringLiteral(
      "^(env|flatpak|flatpak-spawn|gamemoderun|gamescope|mangohud|prime-run|steam-run|systemd-run|nice|"
      "ionice|chrt|taskset|setsid|nohup|stdbuf|busybox|toybox|xterm|uxterm|"
      "alacritty|kitty|foot|ghostty|wezterm|konsole|gnome-terminal|xfce4-terminal|urxvt)$"));
  if (wrapper.match(QFileInfo(program).fileName()).hasMatch()) return false;
  static const QRegularExpression link(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"));
  for (const QString& argument : command.arguments) {
    if (link.match(argument).hasMatch()) return false;
  }
  return true;
}

}  // namespace

bool GameLauncher::watchesEarlyExit(const QString& source) {
  return isDirectSourceName(source) || isEmulatorSourceName(source) ||
         source == QLatin1String("Xenia") || source == QLatin1String("Lichii") ||
         source == QLatin1String("GOG");
}

QString GameLauncher::launchLogDirectory() {
  return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)) +
         QStringLiteral("/omakade/launch-logs");
}

QString GameLauncher::launchLogPath(const QString& source, const QString& appId) {
  static const QRegularExpression unsafe(QStringLiteral("[^a-z0-9]+"));
  QString name = source.toLower().replace(unsafe, QStringLiteral("-"));
  while (name.startsWith(QLatin1Char('-'))) name.remove(0, 1);
  while (name.endsWith(QLatin1Char('-'))) name.chop(1);
  if (name.isEmpty()) name = QStringLiteral("game");
  const QByteArray hash = QCryptographicHash::hash((source + QLatin1Char('\n') + appId).toUtf8(),
                                                   QCryptographicHash::Sha256)
                              .toHex()
                              .left(16);
  return launchLogDirectory() + QLatin1Char('/') + name + QLatin1Char('-') +
         QString::fromLatin1(hash) + QStringLiteral(".log");
}

bool GameLauncher::trimLaunchLog(const QString& path, qint64 cap) {
  QFile file(path);
  if (cap <= 0 || !file.exists() || file.size() <= cap) return false;
  if (!file.open(QIODevice::ReadWrite)) return false;
  // The game appends after whatever this leaves, so its newest output stays last. Like any
  // copy and truncate rotation, output the game writes while this runs can be lost or
  // overwritten near the cut. Only log text is at stake, so that is accepted.
  const qint64 keep = cap / 2;
  if (!file.seek(file.size() - keep)) return false;
  QByteArray tail = file.read(keep);
  const qsizetype lineStart = tail.indexOf('\n');
  if (lineStart >= 0) tail.remove(0, lineStart + 1);
  tail.prepend("--- Omakade removed older output to keep this log small ---\n");
  return file.resize(0) && file.seek(0) && file.write(tail) == tail.size();
}

int GameLauncher::trimLaunchLogs() {
  int trimmed = 0;
  const QFileInfoList logs =
      QDir(launchLogDirectory()).entryInfoList({QStringLiteral("*.log")}, QDir::Files);
  for (const QFileInfo& log : logs) {
    if (trimLaunchLog(log.absoluteFilePath())) ++trimmed;
  }
  return trimmed;
}

void GameLauncher::forgetEarlyExit(const QString& source, const QString& appId) {
  for (auto& process : m_trackedProcesses) {
    if (process.installation.value(QStringLiteral("source")).toString().compare(source, Qt::CaseInsensitive) == 0 &&
        process.installation.value(QStringLiteral("appId")).toString() == appId)
      process.watchEarlyExit = false;
  }
}

bool GameLauncher::openLaunchLog(const QString& path) const {
  const QFileInfo log(path);
  if (!log.isFile() || QDir::cleanPath(log.absolutePath()) != launchLogDirectory()) return false;
  return QDesktopServices::openUrl(QUrl::fromLocalFile(log.absoluteFilePath()));
}

int GameLauncher::sweepStaleMangoConfigs() {
  const int stats = GamingTools::sweepStaleStats();
  const QFileInfoList configs =
      QDir(mangoDirectory()).entryInfoList({QStringLiteral("omakade-*.conf")}, QDir::Files);
  if (configs.isEmpty()) return stats;
  // A game keeps the path in its environment for as long as it runs.
  QSet<QString> inUse;
  const QByteArray key = "MANGOHUD_CONFIGFILE=";
  const QStringList processes =
      QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString& pid : processes) {
    if (pid.isEmpty() || !pid.front().isDigit()) continue;
    QFile environment(QStringLiteral("/proc/") + pid + QStringLiteral("/environ"));
    if (!environment.open(QIODevice::ReadOnly)) continue;
    const QList<QByteArray> entries = environment.read(1024 * 1024).split('\0');
    for (const QByteArray& entry : entries) {
      if (entry.startsWith(key))
        inUse.insert(QDir::cleanPath(QString::fromLocal8Bit(entry.mid(key.size()))));
    }
  }
  // A game starting right now may not have its process yet.
  const QDateTime settled = QDateTime::currentDateTime().addSecs(-60);
  int removed = 0;
  for (const QFileInfo& config : configs) {
    if (inUse.contains(QDir::cleanPath(config.absoluteFilePath())) ||
        config.lastModified() > settled)
      continue;
    if (QFile::remove(config.absoluteFilePath())) ++removed;
  }
  return removed + stats;
}

bool GameLauncher::gameRunning() const {
  if (!m_trackedProcesses.isEmpty()) return true;
  for (const auto& session : m_windowSessions)
    if (!session.address.isEmpty()) return true;
  return false;
}

bool GameLauncher::startTracked(const LaunchCommand& command, const QString& workingDirectory) {
  return startCommand(command, true, workingDirectory);
}

bool GameLauncher::startCommand(const LaunchCommand& command, bool track,
                                const QString& workingDirectory,
                                const QProcessEnvironment& environment) {
  QProcess process;
  if (!workingDirectory.isEmpty()) {
    process.setWorkingDirectory(workingDirectory);
  }
  auto launchEnvironment = environment.isEmpty() ? QProcessEnvironment::systemEnvironment() : environment;
  const auto source = m_launchIdentity.value("source").toString();
  const bool watchEarlyExit = track && watchesEarlyExit(source);
  // The gaming tools apply only to a game Omakade starts and follows itself.
  const auto tools = track && GamingTools::scope(source) == GamingTools::Scope::Omakade
                         ? GamingTools::resolve(toolChoices(m_launchToolsKey), m_gameModeDefault,
                                                m_overlayDefault, GamingTools::installed())
                         : GamingTools::Plan{};
  QString logPath;
  // Its own session, so what it leaves running can be told apart from it having ended.
  if (watchEarlyExit) process.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
  if (watchEarlyExit && m_keepLaunchLogs) {
    logPath = prepareLaunchLog(source, m_launchIdentity.value("appId").toString(), command);
    if (!logPath.isEmpty()) {
      process.setStandardOutputFile(logPath, QIODevice::Append);
      process.setStandardErrorFile(logPath, QIODevice::Append);
    }
  }
  // MangoHud loads hidden for the guide's stats, and shows its overlay when the game uses it.
  QList<QPair<QString, QString>> mango;
  if (track && (isDirectSourceName(source) || isEmulatorSourceName(source) || tools.overlay) &&
      !QStandardPaths::findExecutable("mangohud").isEmpty()) {
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/guide-mangohud";
    const auto socket = "omakade-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto config = directory + '/' + socket + ".conf";
    QSettings settings;
    QSaveFile file(config);
    if (QDir().mkpath(directory) && file.open(QIODevice::WriteOnly)) {
      const auto bytes = GuideActions::mangoConfig(socket, settings.value("guide/hud", "off").toString(), settings.value("guide/limit", 0).toInt(), tools.overlay).toUtf8();
      if (file.write(bytes) == bytes.size() && file.commit()) {
        const auto variables = GuideActions::mangoEnvironment({}, true, config, tools.overlay);
        for (const auto& name : variables.keys()) mango.append({name, variables.value(name)});
        m_launchIdentity.insert("mangoSocket", socket);
      }
    }
  }
  // Gamescope opens at the size of the display the game opens on, and writes the frame rate
  // the guide reads.
  GamingTools::Display display;
  QString statsPath;
  if (tools.gamescope) {
    const QString output = m_displayOutput ? m_displayOutput() : QString();
    display = GamingTools::display(m_monitorsReader ? m_monitorsReader() : QByteArray(), output);
    const auto directory = GamingTools::statsDirectory();
    if (QDir().mkpath(directory)) {
      QFile::setPermissions(directory, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
      // Gamescope only opens the file, so it is made here, private to the user.
      const QString path = directory + "/omakade-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".stats";
      QFile stats(path);
      if (stats.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        stats.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        statsPath = path;
        m_launchIdentity.insert("gamescopeStats", statsPath);
      }
    }
  }
  // Epic's launcher prints its games' command lines, which carry a login code; keep its
  // output out of Omakade's own.
  if (QFileInfo(command.program).fileName() == QStringLiteral("EpicGamesLauncher")) {
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
  }
  // Re-validate and apply per-game Proton runner for umu-run launches (GOG / Battle.net).
  LaunchCommand effectiveCommand = command;
  if (effectiveCommand.program == QLatin1String("env")) {
    const int umuIdx = effectiveCommand.arguments.indexOf(QStringLiteral("umu-run"));
    if (umuIdx >= 0) {
      QString resolvedProton;
      if (!tools.protonRunner.isEmpty()) {
        resolvedProton = GamingTools::resolveProtonRunner(tools.protonRunner);
        if (resolvedProton.isEmpty()) {
          setError(QStringLiteral("Selected Proton runner '%1' is no longer installed. Choose "
                                  "another runner in Launch Setup.")
                       .arg(tools.protonRunner));
          return false;
        }
      } else {
        // Resolve Battle.net's placeholder PROTONPATH=GE-Proton to an installed runner when present.
        const int existingIdx = effectiveCommand.arguments.indexOf(QStringLiteral("PROTONPATH=GE-Proton"));
        if (existingIdx >= 0 && existingIdx < umuIdx) {
          const auto discovered = GamingTools::discoveredProtonRunners();
          if (!discovered.isEmpty()) resolvedProton = discovered.first().path;
        }
      }
      if (!resolvedProton.isEmpty()) {
        int protonIdx = -1;
        for (int idx = 0; idx < umuIdx; ++idx) {
          if (effectiveCommand.arguments.at(idx).startsWith(QStringLiteral("PROTONPATH="))) {
            protonIdx = idx;
            break;
          }
        }
        const QString assignment = QStringLiteral("PROTONPATH=") + resolvedProton;
        if (protonIdx >= 0) {
          effectiveCommand.arguments[protonIdx] = assignment;
        } else {
          effectiveCommand.arguments.insert(umuIdx, assignment);
        }
      }
    }
  }
  const auto wrapped =
      GamingTools::wrap(effectiveCommand, launchEnvironment, tools, mango, display, statsPath);
  process.setProgram(wrapped.command.program);
  process.setArguments(wrapped.command.arguments);
  process.setProcessEnvironment(wrapped.environment);
  qint64 pid = 0;
  if (!process.startDetached(&pid)) {
    removeMangoConfig(m_launchIdentity);
    m_launchIdentity.remove("mangoSocket");
    m_launchIdentity.remove("gamescopeStats");
    return false;
  }
  m_lastLaunchedPid = pid;
  if (track && pid > 0) {
    // The game's own command decides, not the tools around it.
    trackProcess(pid, watchEarlyExit && (!isDirectSourceName(source) || runsTheGameItself(command)),
                 logPath);
  }
  return true;
}

void GameLauncher::trackProcess(qint64 pid, bool watchEarlyExit, const QString& logPath) {
  const qint64 startTime = processStartTime(pid);
  if (startTime < 0) {
    // Already gone. A wrapper that left the game running, or anything else that was a
    // launcher stub handing the game off, is not reported; a game Omakade runs itself
    // that left nothing running closed at once. Settings a running game may still read
    // are left for the startup sweep.
    const bool handedOff = sessionsWithProcesses({pid}).contains(pid);
    if (!handedOff) removeMangoConfig(m_launchIdentity);
    if (watchEarlyExit && !handedOff) {
      QMetaObject::invokeMethod(
          this, [this, game = earlyExitGame(m_launchIdentity, logPath)] { emit gameClosedEarly(game); },
          Qt::QueuedConnection);
    }
    return;
  }
  const bool wasRunning = gameRunning();
  m_trackedProcesses.append({pid, startTime, m_launchIdentity, QDateTime::currentSecsSinceEpoch(),
                             QDateTime::currentMSecsSinceEpoch(), logPath, watchEarlyExit});
  if (!m_trackTimer.isActive()) {
    m_trackTimer.start();
  }
  if (!wasRunning) {
    emit gameRunningChanged();
  }
  emit trackedGamesChanged();
}

QVariantList GameLauncher::trackedGames() const {
  QVariantList games;
  for (const auto& process : m_trackedProcesses) {
    if (process.installation.isEmpty() || processStartTime(process.pid) != process.startTime) continue;
    auto game = process.installation;
    game.insert("pid", process.pid);
    game.insert("procStart", process.startTime);
    game.insert("elapsedSeconds", QDateTime::currentSecsSinceEpoch() - process.startedAt);
    games.append(game);
  }
  // A window session is its window. It never carries a pid: the window may be the user's
  // own browser, and anything that read a pid here could signal it.
  for (const auto& session : m_windowSessions) {
    if (session.address.isEmpty()) continue;
    auto game = session.installation;
    game.insert("kind", QString::fromLatin1(WindowSession::kKind));
    game.insert("address", session.address);
    game.insert("windowClass", session.windowClass);
    game.insert("elapsedSeconds", QDateTime::currentSecsSinceEpoch() - session.startedAt);
    games.append(game);
  }
  return games;
}

bool GameLauncher::launchWindowSession(const QString& source, const QString& id,
                                       const QString& launchTarget) {
  QString program, directory, error;
  QStringList arguments;
  // Source-specific argument validation: every web app source validates its exact
  // allowed arguments rather than accepting arbitrary launcher flags from cache.
  const bool validBase =
      ManualGameModel::validateLaunch(launchTarget, id, &program, &arguments, &directory, &error);
  bool validSourceArgs = false;
  if (source == QLatin1String("Game Vibes")) {
    validSourceArgs = validBase && arguments == QStringList{id} && GameVibesScanner::validName(id);
  } else if (source == QLatin1String("Xbox Cloud Gaming")) {
    if (validBase && arguments.size() == 1) {
      const QString& arg = arguments.first();
      validSourceArgs = XboxCloudScanner::isAllowedUrl(arg) ||
                        (arg.startsWith(QStringLiteral("--app=")) &&
                         XboxCloudScanner::isAllowedUrl(arg.mid(6)));
    }
  }
  if (!validSourceArgs) {
    setError(QStringLiteral("%1, or this entry, is missing or invalid. Rescan %1 in Settings.")
                 .arg(source));
    return false;
  }
  QProcess process;
  process.setProgram(program);
  process.setArguments(arguments);
  process.setWorkingDirectory(directory);
  // Omarchy web app launchers run under set -u and need OMARCHY_PATH, which only Hyprland's
  // own environment sets.
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("OMARCHY_PATH"), GameVibesScanner::omarchyRoot());
  process.setProcessEnvironment(environment);
  process.setStandardOutputFile(QProcess::nullDevice());
  QString logPath;
  qint64 logOffset = 0;
  if (m_keepLaunchLogs) {
    logPath = prepareLaunchLog(source, id, {program, arguments});
    logOffset = logPath.isEmpty() ? 0 : QFileInfo(logPath).size();
  }
  process.setStandardErrorFile(logPath.isEmpty() ? QProcess::nullDevice() : logPath, QIODevice::Append);
  if (!process.startDetached()) {
    setError(QStringLiteral("Could not start %1. Check that it is installed.").arg(source));
    return false;
  }
  // The launcher may become the browser or hand the game to one already open, so its pid
  // names nothing Omakade may follow or signal.
  m_lastLaunchedPid = 0;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  // One window holds every Game Vibes game, so a launch while it is followed switches that
  // window to this game rather than opening another.
  auto existing = std::find_if(m_windowSessions.begin(), m_windowSessions.end(), [&source](const auto& session) {
    return session.installation.value("source").toString() == source;
  });
  WindowTracked session{m_launchIdentity, {}, {}, now / 1000, now + m_windowTimeoutMs, logPath, logOffset};
  if (existing != m_windowSessions.end()) {
    session.address = existing->address;
    session.windowClass = existing->windowClass;
    *existing = session;
  } else {
    m_windowSessions.append(session);
  }
  if (!m_windowTimer.isActive()) m_windowTimer.start();
  emit trackedGamesChanged();
  // Look now rather than in a second: the window is often open already.
  QTimer::singleShot(0, this, &GameLauncher::pollWindowSessions);
  setError({});
  return true;
}

void GameLauncher::pollWindowSessions() {
  if (m_windowPolling) return;
  if (m_windowSessions.isEmpty()) {
    m_windowTimer.stop();
    return;
  }
  m_windowPolling = true;
  auto* process = new QProcess(this);
  auto finished = std::make_shared<bool>(false);
  const auto complete = [this, process, finished](bool ok) {
    if (*finished) return;
    *finished = true;
    m_windowPolling = false;
    const QJsonDocument document = QJsonDocument::fromJson(process->readAllStandardOutput());
    process->deleteLater();
    applyWindowClients(ok && document.isArray(), document.array());
  };
  connect(process, &QProcess::finished, this, [complete](int code, QProcess::ExitStatus status) {
    complete(status == QProcess::NormalExit && code == 0);
  });
  connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) complete(false);
  });
  QTimer::singleShot(1500, process, [process] { process->kill(); });
  process->start(QStringLiteral("hyprctl"), {QStringLiteral("-j"), QStringLiteral("clients")});
}

void GameLauncher::applyWindowClients(bool ok, const QJsonArray& clients) {
  const bool wasRunning = gameRunning();
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  QList<WindowTracked> failed;
  bool changed = false;
  QSet<QString> claimedAddresses;
  for (const auto& s : std::as_const(m_windowSessions)) {
    if (!s.address.isEmpty()) claimedAddresses.insert(s.address);
  }
  for (auto it = m_windowSessions.begin(); it != m_windowSessions.end();) {
    const QString source = it->installation.value("source").toString();
    // A compositor that did not answer leaves everything as it was.
    if (ok) {
      QSet<QString> excluded = claimedAddresses;
      excluded.remove(it->address);
      const QJsonObject client = WindowSession::find(clients, source, it->address, excluded);
      if (!client.isEmpty()) {
        const QString address = client.value("address").toString();
        const QString windowClass = client.value("class").toString();
        changed = changed || address != it->address || windowClass != it->windowClass;
        it->address = address;
        it->windowClass = windowClass;
        claimedAddresses.insert(address);
        ++it;
        continue;
      }
      if (!it->address.isEmpty()) {
        it = m_windowSessions.erase(it); // Its window closed: the game is over.
        changed = true;
        continue;
      }
    }
    if (it->address.isEmpty() && now >= it->deadlineMs) {
      failed.append(*it);
      it = m_windowSessions.erase(it);
      changed = true;
      continue;
    }
    ++it;
  }
  if (m_windowSessions.isEmpty()) m_windowTimer.stop();
  if (wasRunning != gameRunning()) emit gameRunningChanged();
  if (changed) emit trackedGamesChanged();
  for (const auto& session : std::as_const(failed)) {
    // What the launcher printed this time, such as "No game called ..." or "Failed to
    // start Game Vibes Studio server".
    QString printed;
    QFile log(session.logPath);
    if (!session.logPath.isEmpty() && log.open(QIODevice::ReadOnly) && log.seek(session.logOffset)) {
      QStringList lines = QString::fromUtf8(log.read(64 * 1024)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
      lines.removeIf([](const QString& line) { return line.startsWith(QStringLiteral("--- ")); });
      printed = lines.mid(qMax(0, int(lines.size()) - 3)).join(QLatin1Char(' ')).simplified().left(300);
    }
    const QString rawSource = session.installation.value("source").toString();
    const QString failedSource = rawSource.isEmpty() ? QStringLiteral("Game Vibes") : rawSource;
    const QString message = printed.isEmpty() ? QStringLiteral("%1 did not open.").arg(failedSource)
                                              : QStringLiteral("%1 did not open: %2").arg(failedSource, printed);
    setError(message);
    auto game = earlyExitGame(session.installation, session.logPath);
    game.insert("reason", QStringLiteral("notOpened"));
    game.insert("message", message);
    emit gameClosedEarly(game);
  }
}

void GameLauncher::pollTrackedProcesses() {
  const bool wasRunning = gameRunning();
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  QList<TrackedProcess> ended;
  m_trackedProcesses.removeIf([&ended](const TrackedProcess& process) {
    if (processStartTime(process.pid) == process.startTime) return false;
    ended.append(process);
    return true;
  });
  for (const auto& process : std::as_const(m_trackedProcesses)) {
    if (!process.logPath.isEmpty()) trimLaunchLog(process.logPath);
  }
  // A wrapper's game, or a launcher it handed off to, can outlive the process Omakade
  // started. It may still read its MangoHud settings, which the startup sweep removes later.
  QSet<qint64> endedSessions;
  for (const auto& process : std::as_const(ended)) endedSessions.insert(process.pid);
  const QSet<qint64> handedOff = sessionsWithProcesses(std::move(endedSessions));
  for (const auto& process : std::as_const(ended)) {
    if (!process.logPath.isEmpty()) trimLaunchLog(process.logPath);
    if (!handedOff.contains(process.pid)) removeMangoConfig(process.installation);
  }
  if (!ended.isEmpty()) repairRetroArchHome();
  if (m_trackedProcesses.isEmpty()) {
    m_trackTimer.stop();
  }
  if (wasRunning != gameRunning()) {
    emit gameRunningChanged();
  }
  if (!ended.isEmpty()) emit trackedGamesChanged();
  for (const auto& process : std::as_const(ended)) {
    if (process.watchEarlyExit && !handedOff.contains(process.pid) && now - process.startedMs <= m_earlyExitWindowMs)
      emit gameClosedEarly(earlyExitGame(process.installation, process.logPath));
  }
}

void GameLauncher::setPreferStandaloneEmulators(bool value) {
  m_preferStandaloneEmulators = value;
}

void GameLauncher::setRetroArchHomeOwner(std::function<bool()> owner) {
  m_retroArchHomeOwner = std::move(owner);
  repairRetroArchHome(); // A session that ended while Omakade was closed.
}

LaunchCommand GameLauncher::withRetroArchHome(LaunchCommand command) const {
  const bool flatpak = command.program == QStringLiteral("flatpak") &&
                       command.arguments.value(1) == QStringLiteral("org.libretro.RetroArch");
  if ((command.program != QStringLiteral("retroarch") && !flatpak) || !m_retroArchHomeOwner ||
      !m_retroArchHomeOwner())
    return command;
  const QString override = RetroArchHome::prepare(RetroArchHome::paths(flatpak));
  qInfo().noquote() << (override.isEmpty() ? QStringLiteral("RetroArch: its own menu button is kept")
                                           : QStringLiteral("RetroArch: Home is left to the guide"));
  if (override.isEmpty()) return command;
  // Flatpak's own arguments come first: run org.libretro.RetroArch.
  const int at = flatpak ? 2 : 0;
  command.arguments.insert(at, QStringLiteral("--appendconfig"));
  command.arguments.insert(at + 1, override);
  return command;
}

void GameLauncher::repairRetroArchHome() const {
  if (RetroArchHome::retroArchRunning()) return;
  RetroArchHome::repair(RetroArchHome::paths(false));
  RetroArchHome::repair(RetroArchHome::paths(true));
}

QString GameLauncher::lastError() const { return m_lastError; }

LaunchCommand GameLauncher::lutrisCommand(const QString& id, bool flatpak) {
  if (!validLutrisId(id)) {
    return {};
  }
  const QString target = QStringLiteral("lutris:rungameid/%1").arg(id);
  return flatpak
             ? LaunchCommand{QStringLiteral("flatpak"),
                             {QStringLiteral("run"), QStringLiteral("net.lutris.Lutris"), target}}
             : LaunchCommand{QStringLiteral("lutris"), {target}};
}

LaunchCommand GameLauncher::heroicCommand(const QString& id, const QString& runner, bool flatpak) {
  if (!validHeroicTarget(id, runner)) {
    return {};
  }
  QUrl url(QStringLiteral("heroic://launch"));
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("appName"), id);
  query.addQueryItem(QStringLiteral("runner"), runner);
  query.addQueryItem(QStringLiteral("gui"), QStringLiteral("false"));
  url.setQuery(query);
  const QString target = url.toString(QUrl::FullyEncoded);
  return flatpak
             ? LaunchCommand{QStringLiteral("flatpak"),
                             {QStringLiteral("run"), QStringLiteral("com.heroicgameslauncher.hgl"),
                              QStringLiteral("--no-gui"), target}}
             : LaunchCommand{QStringLiteral("heroic"), {QStringLiteral("--no-gui"), target}};
}

LaunchCommand GameLauncher::faugusCommand(const QString& id, bool flatpak) {
  if (!validFaugusId(id)) {
    return {};
  }
  return flatpak
             ? LaunchCommand{QStringLiteral("flatpak"),
                             {QStringLiteral("run"),
                              QStringLiteral("--command=/app/bin/faugus-launcher"),
                              QStringLiteral("io.github.Faugus.faugus-launcher"),
                              QStringLiteral("--game"), id}}
             : LaunchCommand{QStringLiteral("faugus-launcher"),
                             {QStringLiteral("--game"), id}};
}

LaunchCommand GameLauncher::xodusCommand(const QString& profileRoot, const QString& id) {
  const bool game = !id.isNull();
  if (game && !XodusScanner::validGameId(id)) {
    return {};
  }
  const QString script = XodusScanner::launchScript(profileRoot, game);
  if (script.isEmpty()) {
    return {};
  }
  return game ? LaunchCommand{script, {id}} : LaunchCommand{script, {}};
}

LaunchCommand GameLauncher::retroArchCommand(const QString& contentPath, const QString& corePath,
                                             bool flatpak) {
  if (contentPath.trimmed().isEmpty() || corePath.trimmed().isEmpty() ||
      corePath == QStringLiteral("DETECT")) {
    return {};
  }
  // Emulators keep their own windowed or fullscreen setting, and a game started from a
  // launcher should fill the screen whichever way that is set, so each one is asked explicitly.
  return flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                 {QStringLiteral("run"), QStringLiteral("org.libretro.RetroArch"),
                                  QStringLiteral("--fullscreen"), QStringLiteral("-L"), corePath,
                                  contentPath}}
                 : LaunchCommand{QStringLiteral("retroarch"),
                                 {QStringLiteral("--fullscreen"), QStringLiteral("-L"), corePath,
                                  contentPath}};
}

LaunchCommand GameLauncher::resolvedCartridgeCommand(const QString& contentPath,
                                                     const QString& corePath, bool flatpak,
                                                     bool preferStandalone,
                                                     const QString& standaloneExecutable,
                                                     const QString& mappedCorePath,
                                                     bool retroArchAvailable) {
  if (contentPath.trimmed().isEmpty() || contentPath.contains(QChar::Null)) return {};
  const bool havePlaylistCore =
      !corePath.trimmed().isEmpty() && corePath != QStringLiteral("DETECT");
  if (havePlaylistCore) {
    return retroArchAvailable ? retroArchCommand(contentPath, corePath, flatpak) : LaunchCommand{};
  }
  const bool archiveEntry = retroArchArchiveSeparator(contentPath) >= 0;
  if (!archiveEntry && preferStandalone && !standaloneExecutable.isEmpty()) {
    return LaunchCommand{standaloneExecutable, {contentPath}};
  }
  if (retroArchAvailable && !mappedCorePath.isEmpty()) {
    return retroArchCommand(contentPath, mappedCorePath, flatpak);
  }
  if (!archiveEntry && !standaloneExecutable.isEmpty()) {
    return LaunchCommand{standaloneExecutable, {contentPath}};
  }
  return {};
}

LaunchCommand GameLauncher::pcsx2Command(const QString& id, bool isElf, bool flatpak) {
  if (!validPcsx2Id(id)) {
    return {};
  }
  // PCSX2 boots a disc image by passing its path directly; ELF entries need -elf <file>.
  if (!id.startsWith(QStringLiteral("path:"))) {
    return {};
  }
  const QString target = id.mid(5);
  // -nogui hides PCSX2's main window while running and implies -batch (exits when the game stops).
  QStringList arguments{QStringLiteral("-nogui"), QStringLiteral("-fullscreen")};
  if (isElf) {
    arguments << QStringLiteral("-elf") << target;
  } else {
    arguments << target;
  }
  if (flatpak) {
    QStringList flatpakArguments{QStringLiteral("run"), QStringLiteral("net.pcsx2.PCSX2"),
                                 QStringLiteral("--")};
    flatpakArguments = flatpakArguments + arguments;
    return LaunchCommand{QStringLiteral("flatpak"), flatpakArguments};
  }
  return LaunchCommand{QStringLiteral("pcsx2-qt"), arguments};
}

LaunchCommand GameLauncher::rpcs3Command(const QString& id, const QString& launchTarget,
                                        bool flatpak) {
  QString target = launchTarget.trimmed();
  if (target.startsWith(QStringLiteral("path:"))) {
    target = target.mid(5);
  }
  if (target.isEmpty() && id.startsWith(QStringLiteral("path:"))) {
    target = id.mid(5);
  }
  if (target.isEmpty()) {
    if (!validRpcs3TitleId(id)) {
      return {};
    }
    target = QStringLiteral("%RPCS3_GAMEID%:") + id.toUpper();
  } else if (!validRpcs3Path(target) && !target.startsWith(QStringLiteral("%RPCS3_GAMEID%:"))) {
    return {};
  }
  const QStringList arguments{QStringLiteral("--no-gui"), target};
  if (flatpak) {
    QStringList flatpakArguments{QStringLiteral("run"), QStringLiteral("net.rpcs3.RPCS3")};
    flatpakArguments += arguments;
    return LaunchCommand{QStringLiteral("flatpak"), flatpakArguments};
  }
  return LaunchCommand{QStringLiteral("rpcs3"), arguments};
}

LaunchCommand GameLauncher::ppssppCommand(const QString& path, bool flatpak) {
  if (!validPspPath(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  if (flatpak) {
    if (!ppssppFlatpakCanLoad(target)) {
      return {};
    }
    return LaunchCommand{QStringLiteral("flatpak"),
                         {QStringLiteral("run"), QStringLiteral("org.ppsspp.PPSSPP"),
                          QStringLiteral("--"), target}};
  }
  return LaunchCommand{QStringLiteral("PPSSPPSDL"), {target}};
}

bool GameLauncher::ppssppFlatpakCanLoad(const QString& path) {
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  const QString sandbox =
      QDir::homePath() + QStringLiteral("/.var/app/org.ppsspp.PPSSPP/");
  const QString clean = QDir::cleanPath(target);
  return clean.startsWith(sandbox);
}

LaunchCommand GameLauncher::ryujinxCommand(const QString& id, const QString& nativeExecutable,
                                           const QString& flatpakAppId) {
  if (!validRyujinxId(id)) {
    return {};
  }
  const QString target = id.startsWith(QStringLiteral("path:")) ? id.mid(5) : id;
  if (!nativeExecutable.isEmpty()) {
    return LaunchCommand{nativeExecutable, {target}};
  }
  if (flatpakAppId.isEmpty()) {
    return {};
  }
  return LaunchCommand{QStringLiteral("flatpak"),
                       {QStringLiteral("run"), flatpakAppId, QStringLiteral("--"), target}};
}

LaunchCommand GameLauncher::shadps4Command(const QString& path, const QString& nativeExecutable,
                                           const QString& flatpakAppId) {
  if (!validShadps4Path(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  if (!nativeExecutable.isEmpty()) {
    return LaunchCommand{nativeExecutable,
                         {QStringLiteral("-f"), QStringLiteral("true"), QStringLiteral("-g"),
                          target}};
  }
  if (flatpakAppId.isEmpty()) {
    return {};
  }
  return LaunchCommand{QStringLiteral("flatpak"),
                       {QStringLiteral("run"), flatpakAppId, QStringLiteral("--"),
                        QStringLiteral("-f"), QStringLiteral("true"), QStringLiteral("-g"),
                        target}};
}

// Batch mode (-b) closes Dolphin with the game, so the tile goes to the game and
// back, not to Dolphin's own window.
LaunchCommand GameLauncher::dolphinCommand(const QString& path, const QString& nativeExecutable,
                                           bool flatpak) {
  if (!validDolphinPath(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  if (flatpak) {
    return LaunchCommand{QStringLiteral("flatpak"),
                         {QStringLiteral("run"), QStringLiteral("org.DolphinEmu.dolphin-emu"),
                          QStringLiteral("-C"),
                          QStringLiteral("Dolphin.Display.Fullscreen=True"),
                          QStringLiteral("-b"), QStringLiteral("-e"), target}};
  }
  if (nativeExecutable.isEmpty()) {
    return {};
  }
  return LaunchCommand{nativeExecutable,
                       {QStringLiteral("-C"), QStringLiteral("Dolphin.Display.Fullscreen=True"),
                        QStringLiteral("-b"), QStringLiteral("-e"), target}};
}

LaunchCommand GameLauncher::cemuCommand(const QString& path, bool flatpak) {
  if (!validCemuPath(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  if (flatpak) {
    return LaunchCommand{QStringLiteral("flatpak"),
                         {QStringLiteral("run"), QStringLiteral("info.cemu.Cemu"),
                          QStringLiteral("--"), QStringLiteral("--fullscreen"),
                          QStringLiteral("-g"), target}};
  }
  return LaunchCommand{QStringLiteral("cemu"),
                       {QStringLiteral("--fullscreen"), QStringLiteral("-g"), target}};
}

LaunchCommand GameLauncher::melondsCommand(const QString& path, bool flatpak) {
  if (!validMelondsPath(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  if (flatpak) {
    return LaunchCommand{QStringLiteral("flatpak"),
                         {QStringLiteral("run"), QStringLiteral("net.kuribo64.melonDS"),
                          QStringLiteral("--"), target}};
  }
  return LaunchCommand{QStringLiteral("melonDS"), {target}};
}

LaunchCommand GameLauncher::xeniaCommand(const QString& path) {
  if (!validXeniaPath(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  const QString executable = xeniaExecutable();
  if (executable.isEmpty()) {
    return {};
  }
  return LaunchCommand{executable, {target}};
}

LaunchCommand GameLauncher::lichiiCommand(const QString& path) {
  if (!validLichiiPath(path)) {
    return {};
  }
  const QString target = path.startsWith(QStringLiteral("path:")) ? path.mid(5) : path;
  LaunchCommand command = lichiiLauncher();
  if (!command.isValid()) {
    return {};
  }
  command.arguments.append({QStringLiteral("-f"), QStringLiteral("-g"), target});
  return command;
}

LaunchCommand GameLauncher::battleNetCommand(const QString& id, const QString& prefix,
                                             const QString& runner, bool flatpak) {
  if (!validBattleNetId(id) || !validBattleNetPrefix(prefix) ||
      (runner != QStringLiteral("wine") && runner != QStringLiteral("bottles") &&
       runner != QStringLiteral("proton"))) {
    return {};
  }
  const QString launchCode = BattleNetScanner::launchCodeForProduct(id);
  const QString exe = battleNetExecutable(prefix);
  const QString execArg = QStringLiteral("--exec=launch %1").arg(launchCode);
  if (runner == QStringLiteral("bottles")) {
    const QString bottle = bottlesBottleName(prefix);
    if (bottle.isEmpty()) {
      return {};
    }
    return flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                   {QStringLiteral("run"), QStringLiteral("--command=bottles-cli"),
                                    QStringLiteral("com.usebottles.bottles"), QStringLiteral("run"),
                                    QStringLiteral("-b"), bottle, QStringLiteral("-e"), exe,
                                    QStringLiteral("--"), execArg}}
                   : LaunchCommand{QStringLiteral("bottles-cli"),
                                   {QStringLiteral("run"), QStringLiteral("-b"), bottle,
                                    QStringLiteral("-e"), exe, QStringLiteral("--"), execArg}};
  }
  if (runner == QStringLiteral("proton")) {
    QStringList arguments{QStringLiteral("WINEPREFIX=%1").arg(prefix)};
    if (QFileInfo(prefix + QStringLiteral("/version")).isFile()) {
      arguments.append({QStringLiteral("GAMEID=umu-battlenet"),
                        QStringLiteral("STORE=battlenet"), QStringLiteral("PROTONPATH=GE-Proton"),
                        QStringLiteral("PROTON_VERB=run")});
    }
    arguments.append({QStringLiteral("umu-run"), exe, execArg});
    return {QStringLiteral("env"), arguments};
  }
  return {QStringLiteral("wine"), {exe, execArg}};
}

LaunchCommand GameLauncher::gogCommand(const QString& id, const QString& installPath,
                                       const QString& winePrefix) {
  if (!validGogId(id)) {
    return {};
  }
  const std::optional<GogLaunchTask> task = HeroicScanner::gogLaunchTask(installPath, id);
  if (!task.has_value()) {
    return {};
  }
  if (!task->windows) {
    return {task->executablePath, task->arguments};
  }
  const QString prefix =
      winePrefix.isEmpty()
          ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
                QStringLiteral("/omakade/gog-prefixes/") + id
          : winePrefix;
  QStringList arguments{QStringLiteral("WINEPREFIX=%1").arg(prefix),
                        QStringLiteral("GAMEID=umu-default"), QStringLiteral("STORE=gog"),
                        QStringLiteral("umu-run"), task->executablePath};
  arguments.append(task->arguments);
  return {QStringLiteral("env"), arguments};
}

bool GameLauncher::launch(const QString& source, const QString& id, bool flatpak,
                          const QString& runner, const QString& installPath,
                          const QString& launchTarget, const QString& system) {
  if (m_saveBackups && m_saveBackups->ludusaviBusy()) {
    setError(QStringLiteral(
        "A Ludusavi save restore is in progress. Wait for it to finish before launching."));
    return false;
  }
  const bool keyedById =
      source == QLatin1String("Manual") || source == QLatin1String("Ports") ||
      source == QLatin1String("Minecraft") || source == QLatin1String("GeForce NOW") ||
      source == QLatin1String("Bottles") || source == QLatin1String("Itch.io") ||
      source == QLatin1String("ScummVM") || isWindowSessionSource(source);
  m_launchIdentity = {{"source", source}, {"appId", id}, {"path", keyedById ? id : installPath}};
  if (!runner.isEmpty()) m_launchIdentity.insert("runner", runner);
  // Xodus Nexus runs its game in this prefix, outside the process Omakade starts; the
  // guide finds the game's window by it.
  if (source == QStringLiteral("Xodus Nexus") && !launchTarget.isEmpty())
    m_launchIdentity.insert("winePrefix", launchTarget);
  // Epic's launcher runs each game in a prefix named after it, as Xodus Nexus does.
  if (source.compare(EpicGames::kSource, Qt::CaseInsensitive) == 0) {
    const QString prefix = EpicGames::winePrefix(EpicGames::dataRoot(), id);
    if (!prefix.isEmpty()) m_launchIdentity.insert("winePrefix", prefix);
  }
  m_lastLaunchedPid = 0;
  m_launchToolsKey = setupKey({{"source", source}, {"runner", runner}, {"appId", id}});
  const auto clearIdentity = qScopeGuard([this] { m_launchIdentity.clear(); m_launchToolsKey.clear(); });
  if (QStringList{"RetroArch","PCSX2","RPCS3","PPSSPP","Ryujinx","Cemu","melonDS","Dolphin","shadPS4","RomM"}
          .contains(source))
    return launchPlannedEmulator({{"source",source},{"appId",id},{"flatpak",flatpak},{"runner",runner},{"installPath",installPath},{"launchTarget",launchTarget},{"system",system}});
  if (source.compare(QStringLiteral("Manual"), Qt::CaseInsensitive) == 0) {
    QString program, directory, error;
    QStringList arguments;
    if (!ManualGameModel::validateLaunch(launchTarget, id, &program, &arguments, &directory, &error)) {
      setError(error);
      return false;
    }
    if (!startTracked({program, arguments}, directory)) {
      setError(QStringLiteral("Could not start this native game. Check its executable and permissions."));
      return false;
    }
    setError({});
    return true;
  }
  if (isWindowSessionSource(source)) return launchWindowSession(source, id, launchTarget);
  // Kyty, native ports, Minecraft/Prism, GeForce NOW, Bottles, Itch.io and ScummVM carry
  // the validated command their scan found.
  if (source == QLatin1String("Kyty") || source == QLatin1String("Ports") ||
      source == QLatin1String("Minecraft") || source == QLatin1String("GeForce NOW") ||
      source == QLatin1String("Bottles") || source == QLatin1String("Itch.io") ||
      source == QLatin1String("ScummVM")) {
    QString program, directory, error;
    QStringList arguments;
    if (!ManualGameModel::validateLaunch(launchTarget, id, &program, &arguments, &directory, &error)) {
      setError(QStringLiteral("%1, or the command that runs this game, is missing. Rescan %1 in Settings.")
                   .arg(source));
      return false;
    }
    if (!startTracked({program, arguments}, directory)) {
      setError(QStringLiteral("Could not start %1. Check its installation and permissions.")
                   .arg(source));
      return false;
    }
    setError({});
    return true;
  }
  if (source.compare(QStringLiteral("Faugus"), Qt::CaseInsensitive) != 0 &&
      !installPath.isEmpty() && !installedTargetExists(installPath,
          source.compare(QStringLiteral("RetroArch"), Qt::CaseInsensitive) == 0)) {
    setError(QStringLiteral(
                 "The installed files are missing. Rescan or repair this game in %1.")
                 .arg(source));
    return false;
  }
  if (m_saveBackups &&
      QStringList{"PCSX2","RPCS3","PPSSPP","Ryujinx","shadPS4","Cemu","melonDS","Dolphin"}.contains(source)) {
    const QString key=installPath.isEmpty() ? (id.startsWith("path:")?id.mid(5):launchTarget) : installPath;
    const QString target=(source=="PCSX2" || launchTarget.isEmpty())?key:launchTarget;
    if (!m_saveBackups->protectLaunch(source,key,{},flatpak,id,runner,target)) {
      setError(m_saveBackups->message());return false;
    }
  }
  if (source.compare(QStringLiteral("Steam"), Qt::CaseInsensitive) == 0) {
    const QUrl url = SteamLauncher::launchUrl(id);
    if (!url.isValid() || url.isEmpty()) {
      setError(QStringLiteral("This game has an invalid Steam App ID."));
      return false;
    }
    if (!SteamLauncher::openUrl(url, true)) {
      setError(QStringLiteral("Steam could not open the game. Check that Steam is installed."));
      return false;
    }
    setError({});
    return true;
  }
  if (source.compare(QStringLiteral("Lutris"), Qt::CaseInsensitive) == 0) {
    return launchLutris(id, flatpak, false);
  }
  if (source.compare(QStringLiteral("Heroic"), Qt::CaseInsensitive) == 0) {
    return launchHeroic(id, runner, flatpak, false);
  }
  if (source.compare(QStringLiteral("GOG"), Qt::CaseInsensitive) == 0) {
    return launchGog(id, installPath, false);
  }
  if (source.compare(QStringLiteral("Faugus"), Qt::CaseInsensitive) == 0) {
    return launchFaugus(id, flatpak, false);
  }
  if (source.compare(QStringLiteral("Xodus Nexus"), Qt::CaseInsensitive) == 0) {
    return launchXodus(id, false);
  }
  if (source.compare(EpicGames::kSource, Qt::CaseInsensitive) == 0) {
    return launchEpic(launchTarget.isEmpty() ? id : launchTarget, false);
  }
  if (source.compare(QStringLiteral("RetroArch"), Qt::CaseInsensitive) == 0) {
    return launchRetroArch(installPath, launchTarget, flatpak, false, system);
  }
  if (source.compare(QStringLiteral("PCSX2"), Qt::CaseInsensitive) == 0) {
    return launchPcsx2(id, launchTarget == QStringLiteral("elf"), flatpak, false);
  }
  if (source.compare(QStringLiteral("RPCS3"), Qt::CaseInsensitive) == 0) {
    return launchRpcs3(id, launchTarget, flatpak, false);
  }
  if (source.compare(QStringLiteral("PPSSPP"), Qt::CaseInsensitive) == 0) {
    return launchPpsspp(launchTarget.isEmpty() ? id : launchTarget, flatpak, false);
  }
  if (source.compare(QStringLiteral("Ryujinx"), Qt::CaseInsensitive) == 0) {
    // Title-id ids must launch by the stored ROM path; path: ids carry it already.
    const bool idIsPath = id.startsWith(QStringLiteral("path:"));
    const QString romTarget =
        idIsPath ? id : (launchTarget.isEmpty() ? id : launchTarget);
    return launchRyujinx(romTarget, flatpak, runner, false);
  }
  if (source.compare(QStringLiteral("shadPS4"), Qt::CaseInsensitive) == 0) {
    const QString target = launchTarget.isEmpty() ? (id.startsWith(QStringLiteral("path:"))
                                                         ? id.mid(5)
                                                         : installPath)
                                                  : launchTarget;
    return launchShadps4(target, flatpak, runner, false);
  }
  if (source.compare(QStringLiteral("Cemu"), Qt::CaseInsensitive) == 0) {
    const QString target = launchTarget.isEmpty() ? (id.startsWith(QStringLiteral("path:"))
                                                         ? id.mid(5)
                                                         : installPath)
                                                  : launchTarget;
    return launchCemu(target, flatpak, false);
  }
  if (source.compare(QStringLiteral("melonDS"), Qt::CaseInsensitive) == 0) {
    const QString target = launchTarget.isEmpty() ? (id.startsWith(QStringLiteral("path:"))
                                                         ? id.mid(5)
                                                         : installPath)
                                                  : launchTarget;
    return launchMelonds(target, flatpak, false);
  }
  if (source.compare(QStringLiteral("Dolphin"), Qt::CaseInsensitive) == 0) {
    const QString target = launchTarget.isEmpty() ? (id.startsWith(QStringLiteral("path:"))
                                                         ? id.mid(5)
                                                         : installPath)
                                                  : launchTarget;
    return launchDolphin(target, flatpak, false);
  }
  if (source.compare(QStringLiteral("Xenia"), Qt::CaseInsensitive) == 0) {
    const QString target = launchTarget.isEmpty() ? (id.startsWith(QStringLiteral("path:"))
                                                         ? id.mid(5)
                                                         : installPath)
                                                  : launchTarget;
    return launchXenia(target, false);
  }
  if (source.compare(QStringLiteral("Lichii"), Qt::CaseInsensitive) == 0) {
    const QString target = launchTarget.isEmpty() ? (id.startsWith(QStringLiteral("path:"))
                                                         ? id.mid(5)
                                                         : installPath)
                                                  : launchTarget;
    return launchLichii(target, false);
  }
  if (source.compare(QStringLiteral("Battle.net"), Qt::CaseInsensitive) == 0) {
    return launchBattleNet(id, launchTarget, runner, flatpak, false);
  }
  setError(QStringLiteral("%1 games cannot be launched yet.").arg(source));
  return false;
}

bool GameLauncher::manage(const QString& source, const QString& id, bool flatpak,
                          const QString& runner, const QString& launchTarget) {
  if (source.compare(QStringLiteral("Steam"), Qt::CaseInsensitive) == 0) {
    const QUrl url = SteamLauncher::manageUrl(id);
    if (!url.isValid() || url.isEmpty() || !SteamLauncher::openUrl(url)) {
      setError(QStringLiteral("Steam could not open the game details."));
      return false;
    }
    setError({});
    return true;
  }
  if (source.compare(QStringLiteral("Lutris"), Qt::CaseInsensitive) == 0) {
    return launchLutris(id, flatpak, true);
  }
  if (source.compare(QStringLiteral("Heroic"), Qt::CaseInsensitive) == 0) {
    return launchHeroic(id, runner, flatpak, true);
  }
  if (source.compare(QStringLiteral("GOG"), Qt::CaseInsensitive) == 0) {
    return launchGog(id, {}, true);
  }
  if (source.compare(QStringLiteral("Faugus"), Qt::CaseInsensitive) == 0) {
    return launchFaugus(id, flatpak, true);
  }
  if (source.compare(QStringLiteral("Xodus Nexus"), Qt::CaseInsensitive) == 0) {
    return launchXodus(id, true);
  }
  if (source.compare(EpicGames::kSource, Qt::CaseInsensitive) == 0) {
    return launchEpic({}, true);
  }
  if (source.compare(QStringLiteral("RetroArch"), Qt::CaseInsensitive) == 0) {
    return launchRetroArch({}, {}, flatpak, true);
  }
  if (source.compare(QStringLiteral("PCSX2"), Qt::CaseInsensitive) == 0) {
    return launchPcsx2(id, false, flatpak, true);
  }
  if (source.compare(QStringLiteral("RPCS3"), Qt::CaseInsensitive) == 0) {
    return launchRpcs3(id, launchTarget, flatpak, true);
  }
  if (source.compare(QStringLiteral("PPSSPP"), Qt::CaseInsensitive) == 0) {
    return launchPpsspp(launchTarget.isEmpty() ? id : launchTarget, flatpak, true);
  }
  if (source.compare(QStringLiteral("Ryujinx"), Qt::CaseInsensitive) == 0) {
    return launchRyujinx(id, flatpak, runner, true);
  }
  if (source.compare(QStringLiteral("shadPS4"), Qt::CaseInsensitive) == 0) {
    return launchShadps4(launchTarget.isEmpty() ? id : launchTarget, flatpak, runner, true);
  }
  if (source.compare(QStringLiteral("Cemu"), Qt::CaseInsensitive) == 0) {
    return launchCemu(launchTarget.isEmpty() ? id : launchTarget, flatpak, true);
  }
  if (source.compare(QStringLiteral("melonDS"), Qt::CaseInsensitive) == 0) {
    return launchMelonds(launchTarget.isEmpty() ? id : launchTarget, flatpak, true);
  }
  if (source.compare(QStringLiteral("Dolphin"), Qt::CaseInsensitive) == 0) {
    return launchDolphin(launchTarget.isEmpty() ? id : launchTarget, flatpak, true);
  }
  if (source.compare(QStringLiteral("Xenia"), Qt::CaseInsensitive) == 0) {
    return launchXenia(launchTarget.isEmpty() ? id : launchTarget, true);
  }
  if (source.compare(QStringLiteral("Lichii"), Qt::CaseInsensitive) == 0) {
    return launchLichii(launchTarget.isEmpty() ? id : launchTarget, true);
  }
  if (source.compare(QStringLiteral("Battle.net"), Qt::CaseInsensitive) == 0) {
    return launchBattleNet(id, launchTarget, runner, flatpak, true);
  }
  setError(QStringLiteral("%1 does not provide game management yet.").arg(source));
  return false;
}

bool GameLauncher::install(const QString& source, const QString& id) {
  if (source.compare(QStringLiteral("Steam"), Qt::CaseInsensitive) != 0) {
    setError(QStringLiteral("%1 games cannot be installed here yet.").arg(source));
    return false;
  }
  const QUrl url = SteamLauncher::installUrl(id);
  if (!url.isValid() || url.isEmpty()) {
    setError(QStringLiteral("This game has an invalid Steam App ID."));
    return false;
  }
  if (!SteamLauncher::openUrl(url)) {
    setError(QStringLiteral("Steam could not start the installation."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchLutris(const QString& id, bool flatpak, bool manageOnly) {
  const QString executable = flatpak ? QStringLiteral("flatpak") : QStringLiteral("lutris");
  const bool available = !QStandardPaths::findExecutable(executable).isEmpty();
  LaunchCommand command;
  if (manageOnly) {
    command = flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                      {QStringLiteral("run"), QStringLiteral("net.lutris.Lutris")}}
                      : LaunchCommand{QStringLiteral("lutris"), {}};
  } else {
    command = lutrisCommand(id, flatpak);
  }
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Lutris ID."));
    return false;
  }
  if (!available) {
    setError(flatpak ? QStringLiteral("Flatpak is not installed.")
                     : QStringLiteral("Lutris is not installed."));
    return false;
  }
  if (flatpak) {
    const QString error = flatpakError(QStringLiteral("net.lutris.Lutris"),
                                       QStringLiteral("Lutris"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Lutris could not be started. Open Lutris and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchHeroic(const QString& id, const QString& runner, bool flatpak,
                                bool manageOnly) {
  const QString executable = flatpak ? QStringLiteral("flatpak") : QStringLiteral("heroic");
  const bool available = !QStandardPaths::findExecutable(executable).isEmpty();
  LaunchCommand command;
  if (manageOnly) {
    command =
        flatpak
            ? LaunchCommand{QStringLiteral("flatpak"),
                            {QStringLiteral("run"), QStringLiteral("com.heroicgameslauncher.hgl")}}
            : LaunchCommand{QStringLiteral("heroic"), {}};
  } else {
    command = heroicCommand(id, runner, flatpak);
  }
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Heroic target."));
    return false;
  }
  if (!available) {
    setError(flatpak ? QStringLiteral("Flatpak is not installed.")
                     : QStringLiteral("Heroic is not installed."));
    return false;
  }
  if (flatpak) {
    const QString error = flatpakError(QStringLiteral("com.heroicgameslauncher.hgl"),
                                       QStringLiteral("Heroic"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Heroic could not be started. Open Heroic and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchGog(const QString& id, const QString& installPath, bool manageOnly) {
  if (manageOnly) {
    if (!QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.gog.com/account")))) {
      setError(QStringLiteral("GOG could not open your library."));
      return false;
    }
    setError({});
    return true;
  }
  const LaunchCommand command = gogCommand(id, installPath);
  if (!command.isValid()) {
    setError(QStringLiteral("This GOG installation does not provide a safe launch task."));
    return false;
  }
  if (command.program == QStringLiteral("env") &&
      QStandardPaths::findExecutable(QStringLiteral("umu-run")).isEmpty()) {
    setError(QStringLiteral("Install umu-launcher to run this Windows GOG game."));
    return false;
  }
  if (command.program == QStringLiteral("env")) {
    const QString prefix = command.arguments.constFirst().mid(QStringLiteral("WINEPREFIX=").size());
    if (!QDir().mkpath(prefix)) {
      setError(QStringLiteral("Omakade could not create the GOG Wine prefix."));
      return false;
    }
  }
  const std::optional<GogLaunchTask> task = HeroicScanner::gogLaunchTask(installPath, id);
  if (!task.has_value() || !startCommand(command, true, task->workingDirectory)) {
    setError(QStringLiteral("GOG could not start this game."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchFaugus(const QString& id, bool flatpak, bool manageOnly) {
  const QString executable = flatpak ? QStringLiteral("flatpak")
                                     : QStringLiteral("faugus-launcher");
  if (QStandardPaths::findExecutable(executable).isEmpty()) {
    setError(flatpak ? QStringLiteral("Flatpak is not installed.")
                     : QStringLiteral("Faugus is not installed."));
    return false;
  }
  if (flatpak) {
    const QString error = flatpakError(QStringLiteral("io.github.Faugus.faugus-launcher"),
                                       QStringLiteral("Faugus"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  const LaunchCommand command =
      manageOnly
          ? (flatpak
                 ? LaunchCommand{QStringLiteral("flatpak"),
                                 {QStringLiteral("run"),
                                  QStringLiteral("io.github.Faugus.faugus-launcher")}}
                 : LaunchCommand{QStringLiteral("faugus-launcher"), {}})
          : faugusCommand(id, flatpak);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Faugus ID."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Faugus could not be started. Open Faugus and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchXodus(const QString& id, bool manageOnly) {
  if (!manageOnly && !XodusScanner::validGameId(id)) {
    setError(QStringLiteral("This game has an invalid Xodus Nexus ID."));
    return false;
  }
  // Nexus keeps one profile, in the same place the library scan reads.
  const QString profileRoot = XodusScanner::discoverRoots().value(0);
  const LaunchCommand command =
      manageOnly ? xodusCommand(profileRoot) : xodusCommand(profileRoot, id);
  if (!command.isValid()) {
    // Nexus writes its shortcut scripts each time it starts from its AppImage.
    setError(
        QStringLiteral("Open Xodus Nexus once so Omakade can start its games, then try again."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Xodus Nexus could not be started. Open Xodus Nexus and try again."));
    return false;
  }
  setError({});
  return true;
}

LaunchCommand GameLauncher::epicCommand(const QString& launcherPath, const QString& appId) {
  if (launcherPath.isEmpty() || !QDir::isAbsolutePath(launcherPath)) return {};
  if (appId.isEmpty()) return {launcherPath, {}};
  const QString uri = EpicLauncherScanner::launchUri(appId);
  if (uri.isEmpty()) return {};
  return {launcherPath, {uri}};
}

bool GameLauncher::launchEpic(const QString& appId, bool manageOnly) {
  if (!manageOnly && EpicLauncherScanner::launchUri(appId).isEmpty()) {
    setError(QStringLiteral("This game has an invalid Epic Games ID. Rescan Epic Games in Settings."));
    return false;
  }
  const QString launcher = EpicLauncherScanner::defaultOptions().launcherPath;
  if (launcher.isEmpty()) {
    setError(QStringLiteral("The Epic Games launcher is not installed."));
    return false;
  }
  // The launcher is tracked as Heroic is. When it is already open, the program hands the
  // link to it and exits at once; signing in and first-time setup are the launcher's to show.
  if (!startCommand(epicCommand(launcher, manageOnly ? QString{} : appId), !manageOnly)) {
    setError(QStringLiteral("The Epic Games launcher could not be started. Open it and try again."));
    return false;
  }
  setError({});
  return true;
}

LaunchCommand GameLauncher::plannedCartridgeCommand(const QString& contentPath,
    const QString& corePath, bool flatpak, const QString& system, QString* error,
    QString* errorCategory) const {
  const auto fail = [error, errorCategory](const QString& message, const QString& category) {
    if (error) *error = message;
    if (errorCategory) *errorCategory = category;
    return LaunchCommand{};
  };
  if (error) error->clear();
  if (errorCategory) errorCategory->clear();
  if (contentPath.trimmed().isEmpty() || contentPath.contains(QChar::Null))
    return fail(QStringLiteral("This game has no valid ROM path. Rescan its source."),
                QStringLiteral("content"));
  const bool explicitCore = !corePath.trimmed().isEmpty() && corePath != QStringLiteral("DETECT");
  const ConsoleDefinition* console = ConsoleCatalog::find(cartridgeSystem(contentPath, system));
  QString runtimeError;
  if (QStandardPaths::findExecutable(flatpak ? QStringLiteral("flatpak") : QStringLiteral("retroarch")).isEmpty())
    runtimeError = flatpak ? QStringLiteral("Flatpak is not installed.") : QStringLiteral("RetroArch is not installed.");
  else if (flatpak)
    runtimeError = flatpakError(QStringLiteral("org.libretro.RetroArch"), QStringLiteral("RetroArch"));
  // Do not replace a selected core with another emulator and a different save setup.
  if (explicitCore && !runtimeError.isEmpty())
    return fail(runtimeError, QStringLiteral("runtime"));
  if (explicitCore && !flatpak && !readableCore(corePath))
    return fail(QStringLiteral("The configured RetroArch core is missing or unreadable: %1. Restore this core to keep the game's setup.").arg(corePath),
                QStringLiteral("runtime"));
  const QString standalone = console ? findStandalone(console->standaloneExecutables) : QString{};
  const QString mappedCore = console && runtimeError.isEmpty() ? findRetroArchCore(console->retroArchCores) : QString{};
  const auto command = resolvedCartridgeCommand(contentPath, corePath, flatpak,
      m_preferStandaloneEmulators, standalone, mappedCore, runtimeError.isEmpty());
  if (!command.isValid()) {
    if (retroArchArchiveSeparator(contentPath) >= 0)
      return fail(QStringLiteral("This archive entry needs RetroArch and a compatible core. Install them, or extract the game and rescan its ROM folder."),
                  QStringLiteral("runtime"));
    if (!console)
      return fail(QStringLiteral("Omakade cannot determine this ROM's console. Set the system for its ROM folder in Settings."),
                  QStringLiteral("config"));
    return fail(QStringLiteral("No available emulator or RetroArch core was found for %1. Install a compatible emulator or core.").arg(console->displayName),
                QStringLiteral("runtime"));
  }
  return command;
}

bool GameLauncher::launchRetroArch(const QString& contentPath, const QString& corePath,
                                   bool flatpak, bool manageOnly, const QString& system) {
  QString error;
  const LaunchCommand command = manageOnly
      ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                  {QStringLiteral("run"), QStringLiteral("org.libretro.RetroArch")}}
                 : LaunchCommand{QStringLiteral("retroarch"), {}})
      : plannedCartridgeCommand(contentPath, corePath, flatpak, system, &error);
  if (!command.isValid()) {
    setError(error);
    return false;
  }
  const bool usesRetroArch = command.program == QStringLiteral("retroarch") ||
                             command.program == QStringLiteral("flatpak");
  if (usesRetroArch) {
    const QString executable = flatpak ? QStringLiteral("flatpak") : QStringLiteral("retroarch");
    if (QStandardPaths::findExecutable(executable).isEmpty()) {
      setError(flatpak ? QStringLiteral("Flatpak is not installed.")
                       : QStringLiteral("RetroArch is not installed."));
      return false;
    }
    if (flatpak) {
      const QString error =
          flatpakError(QStringLiteral("org.libretro.RetroArch"), QStringLiteral("RetroArch"));
      if (!error.isEmpty()) {
        setError(error);
        return false;
      }
    }
  } else if (QStandardPaths::findExecutable(command.program).isEmpty()) {
    setError(QStringLiteral("Could not find %1.").arg(command.program));
    return false;
  }
  const LaunchCommand launch = manageOnly ? command : withRetroArchHome(command);
  if (!manageOnly && m_saveBackups) {
    const int coreArgument=command.arguments.indexOf("-L");
    const QString core=coreArgument>=0 && coreArgument+1<command.arguments.size()?command.arguments.at(coreArgument+1):corePath;
    if (!m_saveBackups->protectLaunch(usesRetroArch?"RetroArch":command.program,contentPath,core,flatpak)) {
      setError(m_saveBackups->message());return false;
    }
  }
  if (!startCommand(launch, !manageOnly)) {
    setError(usesRetroArch
                 ? QStringLiteral("RetroArch could not be started. Open RetroArch and try again.")
                 : QStringLiteral("%1 could not be started.").arg(command.program));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchPcsx2(const QString& id, bool isElf, bool flatpak, bool manageOnly) {
  const QString executable = flatpak ? QStringLiteral("flatpak") : QStringLiteral("pcsx2-qt");
  if (QStandardPaths::findExecutable(executable).isEmpty()) {
    setError(flatpak ? QStringLiteral("Flatpak is not installed.")
                     : QStringLiteral("PCSX2 is not installed."));
    return false;
  }
  if (flatpak) {
    const QString error =
        flatpakError(QStringLiteral("net.pcsx2.PCSX2"), QStringLiteral("PCSX2"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  const LaunchCommand command =
      manageOnly
          ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                     {QStringLiteral("run"), QStringLiteral("net.pcsx2.PCSX2")}}
                     : LaunchCommand{QStringLiteral("pcsx2-qt"), {}})
          : pcsx2Command(id, isElf, flatpak);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid PCSX2 target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("PCSX2 could not be started. Open PCSX2 and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchRpcs3(const QString& id, const QString& launchTarget, bool flatpak,
                               bool manageOnly) {
  QString native;
  if (!flatpak) {
    for (const QString& candidate :
         {QStringLiteral("rpcs3"), QStringLiteral("RPCS3"),
          QStringLiteral("rpcs3.AppImage")}) {
      if (!QStandardPaths::findExecutable(candidate).isEmpty()) {
        native = candidate;
        break;
      }
    }
    if (native.isEmpty()) {
      setError(QStringLiteral("RPCS3 is not installed."));
      return false;
    }
  } else {
    const QString error = flatpakError(QStringLiteral("net.rpcs3.RPCS3"), QStringLiteral("RPCS3"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  LaunchCommand command =
      manageOnly ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                            {QStringLiteral("run"),
                                             QStringLiteral("net.rpcs3.RPCS3")}}
                            : LaunchCommand{native, {}})
                 : rpcs3Command(id, launchTarget, flatpak);
  if (!flatpak && !manageOnly) {
    command.program = native;
  }
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid RPCS3 target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("RPCS3 could not be started. Open RPCS3 and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchPpsspp(const QString& path, bool flatpak, bool manageOnly) {
  QString native;
  if (!flatpak) {
    for (const QString& candidate : {QStringLiteral("PPSSPPSDL"), QStringLiteral("ppsspp-qt"),
                                     QStringLiteral("ppsspp"), QStringLiteral("PPSSPP")}) {
      if (!QStandardPaths::findExecutable(candidate).isEmpty()) {
        native = candidate;
        break;
      }
    }
    if (native.isEmpty()) {
      setError(QStringLiteral("PPSSPP is not installed."));
      return false;
    }
  } else {
    const QString error =
        flatpakError(QStringLiteral("org.ppsspp.PPSSPP"), QStringLiteral("PPSSPP"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  if (flatpak && !manageOnly && !ppssppFlatpakCanLoad(path)) {
    setError(QStringLiteral(
        "PPSSPP's Flatpak cannot load a host-resident game because the sandbox is read-only. "
        "Copy the game into PPSSPP's Flatpak storage or use native PPSSPP."));
    return false;
  }
  LaunchCommand command =
      manageOnly ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                            {QStringLiteral("run"),
                                             QStringLiteral("org.ppsspp.PPSSPP")}}
                            : LaunchCommand{native, {}})
                 : ppssppCommand(path, flatpak);
  if (!flatpak && !manageOnly) {
    command.program = native;
  }
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid PPSSPP target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("PPSSPP could not be started. Open PPSSPP and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchRyujinx(const QString& id, bool flatpak, const QString& configuredAppId,
                                 bool manageOnly) {
  QString nativeExecutable;
  QString flatpakAppId;
  if (!flatpak) {
    // Native installs ship the binary under different names depending on the package.
    for (const QString& candidate :
         {QStringLiteral("ryujinx-wrapper"), QStringLiteral("Ryujinx"),
          QStringLiteral("ryujinx")}) {
      if (!QStandardPaths::findExecutable(candidate).isEmpty()) {
        nativeExecutable = candidate;
        break;
      }
    }
    if (nativeExecutable.isEmpty()) {
      setError(QStringLiteral("Ryujinx is not installed."));
      return false;
    }
  }
  if (flatpak) {
    flatpakAppId = configuredAppId;
    if (flatpakAppId != QStringLiteral("io.github.ryubing.Ryujinx") &&
        flatpakAppId != QStringLiteral("org.ryujinx.Ryujinx")) {
      flatpakAppId = installedRyujinxFlatpakId();
    }
    if (flatpakAppId.isEmpty()) {
      setError(QStringLiteral("The Ryujinx Flatpak is not installed."));
      return false;
    }
    const QString error = flatpakError(flatpakAppId, QStringLiteral("Ryujinx"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  const LaunchCommand command =
      manageOnly
          ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                     {QStringLiteral("run"), flatpakAppId}}
                     : LaunchCommand{nativeExecutable, {}})
          : ryujinxCommand(id, nativeExecutable, flatpakAppId);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Ryujinx target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Ryujinx could not be started. Open Ryujinx and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchShadps4(const QString& path, bool flatpak, const QString& configuredAppId,
                                 bool manageOnly) {
  QString nativeExecutable;
  QString flatpakAppId;
  if (!flatpak) {
    for (const QString& candidate :
         {QStringLiteral("shadps4"), QStringLiteral("shadPS4")}) {
      if (!QStandardPaths::findExecutable(candidate).isEmpty()) {
        nativeExecutable = candidate;
        break;
      }
    }
    if (nativeExecutable.isEmpty()) {
      setError(QStringLiteral("shadPS4 is not installed."));
      return false;
    }
  }
  if (flatpak) {
    flatpakAppId = configuredAppId.isEmpty() ? QStringLiteral("net.shadps4.shadPS4")
                                             : configuredAppId;
    const QString error = flatpakError(flatpakAppId, QStringLiteral("shadPS4"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  const LaunchCommand command =
      manageOnly
          ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                     {QStringLiteral("run"), flatpakAppId}}
                     : LaunchCommand{nativeExecutable, {}})
          : shadps4Command(path, nativeExecutable, flatpakAppId);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid shadPS4 target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("shadPS4 could not be started. Open shadPS4 and try again."));
    return false;
  }
  setError({});
  return true;
}

QString GameLauncher::xeniaExecutable() {
  // Xenia ships as AppImages and bare binaries under a handful of names; the
  // user's PATH decides. Common aliases cover canary and canary-experimental.
  for (const QString& candidate :
       {QStringLiteral("xenia_canary"), QStringLiteral("xenia-canary"),
        QStringLiteral("xenia_canary_linux"), QStringLiteral("xenia_canary_linux.AppImage"),
        QStringLiteral("xenia")}) {
    const QString found = QStandardPaths::findExecutable(candidate);
    if (!found.isEmpty()) {
      return found;
    }
  }
  return {};
}

bool GameLauncher::launchXenia(const QString& path, bool manageOnly) {
  if (xeniaExecutable().isEmpty()) {
    setError(QStringLiteral("Xenia is not installed."));
    return false;
  }
  const LaunchCommand command =
      manageOnly ? LaunchCommand{xeniaExecutable(), {}} : xeniaCommand(path);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Xenia target."));
    return false;
  }
  const bool wayland = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty() ||
                       qEnvironmentVariable("XDG_SESSION_TYPE")
                               .compare(QStringLiteral("wayland"), Qt::CaseInsensitive) == 0;
  const QProcessEnvironment environment =
      xeniaLaunchEnvironment(QProcessEnvironment::systemEnvironment(), wayland);
  if (!startCommand(command, !manageOnly, {}, environment)) {
    setError(QStringLiteral("Xenia could not be started. Open Xenia and try again."));
    return false;
  }
  setError({});
  return true;
}

QProcessEnvironment GameLauncher::xeniaLaunchEnvironment(const QProcessEnvironment& base,
                                                         bool waylandSession) {
  if (!waylandSession) {
    return base;
  }
  QProcessEnvironment environment = base;
  if (!environment.contains(QStringLiteral("GDK_BACKEND"))) {
    environment.insert(QStringLiteral("GDK_BACKEND"), QStringLiteral("x11"));
  }
  if (!environment.contains(QStringLiteral("SDL_VIDEODRIVER"))) {
    environment.insert(QStringLiteral("SDL_VIDEODRIVER"), QStringLiteral("x11"));
  }
  return environment;
}

LaunchCommand GameLauncher::lichiiLauncher(QString* workingDirectory) {
  // The release AppImages are named after their platform; a copy on PATH is often renamed.
  for (const QString& candidate :
       {QStringLiteral("lichii"), QStringLiteral("Lichii"), QStringLiteral("lichii.AppImage"),
        QStringLiteral("Lichii.AppImage"), QStringLiteral("lichii-linux-x86_64.AppImage"),
        QStringLiteral("lichii-linux-x86_64-pgo.AppImage"),
        QStringLiteral("lichii-linux-aarch64.AppImage"),
        QStringLiteral("lichii-linux-aarch64-pgo.AppImage")}) {
    const QString found = QStandardPaths::findExecutable(candidate);
    if (!found.isEmpty()) {
      return LaunchCommand{found, {}};
    }
  }
  const auto fromEntry = [workingDirectory](const QString& entryPath) -> LaunchCommand {
    // Reading an entry fails when the program it names is gone.
    const std::optional<DesktopEntry> entry = DesktopEntry::read(entryPath);
    if (!entry.has_value()) {
      return {};
    }
    if (workingDirectory != nullptr) {
      *workingDirectory = entry->directory;
    }
    return LaunchCommand{entry->executable, entry->arguments};
  };
  const QStringList applications = DesktopEntry::applicationDirectories();
  // Lichii's own entry first. The first entry of a file name wins, as it does for a desktop
  // session.
  for (const QString& directory : applications) {
    const QString entryPath = directory + QStringLiteral("/io.github.zortos293.lichii.desktop");
    if (QFileInfo(entryPath).isFile()) {
      return fromEntry(entryPath);
    }
  }
  // AppImage integration tools such as Gear Lever and AppImageLauncher write the entry
  // under a name of their own that still contains "lichii".
  for (const QString& directory : applications) {
    const QFileInfoList entries = QDir(directory).entryInfoList(
        {QStringLiteral("*lichii*.desktop")}, QDir::Files,
        QDir::Name);
    for (const QFileInfo& entry : entries) {
      const LaunchCommand command = fromEntry(entry.absoluteFilePath());
      if (command.isValid()) {
        return command;
      }
    }
  }
  // An AppImage kept in the folders those tools use, without an entry or a PATH link.
  for (const QString& folder : {QStringLiteral("/Applications"), QStringLiteral("/AppImages")}) {
    const QFileInfoList images =
        QDir(QDir::homePath() + folder)
            .entryInfoList({QStringLiteral("lichii*.appimage")}, QDir::Files | QDir::Executable,
                           QDir::Name | QDir::IgnoreCase);
    if (!images.isEmpty()) {
      return LaunchCommand{images.constFirst().absoluteFilePath(), {}};
    }
  }
  return {};
}

bool GameLauncher::launchLichii(const QString& path, bool manageOnly) {
  QString workingDirectory;
  const LaunchCommand launcher = lichiiLauncher(&workingDirectory);
  if (!launcher.isValid()) {
    setError(QStringLiteral("Lichii is not installed."));
    return false;
  }
  const LaunchCommand command = manageOnly ? launcher : lichiiCommand(path);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Lichii target."));
    return false;
  }
  // A desktop entry's Path, as the desktop would use it.
  if (!startCommand(command, !manageOnly, workingDirectory)) {
    setError(QStringLiteral("Lichii could not be started. Open Lichii and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchDolphin(const QString& path, bool flatpak, bool manageOnly) {
  QString native;
  if (!flatpak) {
    for (const QString& candidate : {QStringLiteral("dolphin-emu"), QStringLiteral("dolphin-emu-nogui")}) {
      if (!QStandardPaths::findExecutable(candidate).isEmpty()) {
        native = candidate;
        break;
      }
    }
    if (native.isEmpty()) {
      setError(QStringLiteral("Dolphin is not installed."));
      return false;
    }
  } else {
    const QString error = flatpakError(QStringLiteral("org.DolphinEmu.dolphin-emu"), QStringLiteral("Dolphin"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  const LaunchCommand command =
      manageOnly ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                            {QStringLiteral("run"), QStringLiteral("org.DolphinEmu.dolphin-emu")}}
                            : LaunchCommand{native, {}})
                 : dolphinCommand(path, native, flatpak);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Dolphin target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Dolphin could not be started. Open Dolphin and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchCemu(const QString& path, bool flatpak, bool manageOnly) {
  if (!flatpak && QStandardPaths::findExecutable(QStringLiteral("cemu")).isEmpty() &&
      QStandardPaths::findExecutable(QStringLiteral("Cemu")).isEmpty()) {
    setError(QStringLiteral("Cemu is not installed."));
    return false;
  }
  if (flatpak) {
    const QString error =
        flatpakError(QStringLiteral("info.cemu.Cemu"), QStringLiteral("Cemu"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  const QString native =
      QStandardPaths::findExecutable(QStringLiteral("cemu")).isEmpty()
          ? QStringLiteral("Cemu")
          : QStringLiteral("cemu");
  const LaunchCommand command =
      manageOnly
          ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                     {QStringLiteral("run"), QStringLiteral("info.cemu.Cemu")}}
                     : LaunchCommand{native, {}})
          : cemuCommand(path, flatpak);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Cemu target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("Cemu could not be started. Open Cemu and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchMelonds(const QString& path, bool flatpak, bool manageOnly) {
  QString native;
  if (!flatpak) {
    for (const QString& candidate : {QStringLiteral("melonDS"), QStringLiteral("melonds")}) {
      if (!QStandardPaths::findExecutable(candidate).isEmpty()) {
        native = candidate;
        break;
      }
    }
    if (native.isEmpty()) {
      setError(QStringLiteral("melonDS is not installed."));
      return false;
    }
  } else {
    const QString error =
        flatpakError(QStringLiteral("net.kuribo64.melonDS"), QStringLiteral("melonDS"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  LaunchCommand command =
      manageOnly ? (flatpak ? LaunchCommand{QStringLiteral("flatpak"),
                                            {QStringLiteral("run"),
                                             QStringLiteral("net.kuribo64.melonDS")}}
                            : LaunchCommand{native, {}})
                 : melondsCommand(path, flatpak);
  if (!flatpak && !manageOnly) {
    command.program = native;
  }
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid melonDS target."));
    return false;
  }
  if (!startCommand(command, !manageOnly)) {
    setError(QStringLiteral("melonDS could not be started. Open melonDS and try again."));
    return false;
  }
  setError({});
  return true;
}

bool GameLauncher::launchBattleNet(const QString& id, const QString& prefix, const QString& runner,
                                   bool flatpak, bool manageOnly) {
  LaunchCommand command = battleNetCommand(id, prefix, runner, flatpak);
  if (!command.isValid()) {
    setError(QStringLiteral("This game has an invalid Battle.net target."));
    return false;
  }
  const QString exe = battleNetExecutable(prefix);
  if (!QFileInfo(exe).isFile()) {
    setError(QStringLiteral(
        "Battle.net is not installed in this Wine prefix. Install it, then rescan."));
    return false;
  }
  const QString execArg =
      QStringLiteral("--exec=launch %1").arg(BattleNetScanner::launchCodeForProduct(id));
  const bool bottlesRunner = runner == QStringLiteral("bottles");
  const bool protonRunner = runner == QStringLiteral("proton");
  const bool wineRunner = runner == QStringLiteral("wine");
  if (!bottlesRunner && !protonRunner && !wineRunner) {
    setError(QStringLiteral("This game has an invalid Battle.net runner."));
    return false;
  }
  if (bottlesRunner && QStandardPaths::findExecutable(command.program).isEmpty()) {
    setError(flatpak ? QStringLiteral("Flatpak is not installed.")
                     : QStringLiteral("Bottles is not installed."));
    return false;
  }
  if (bottlesRunner && flatpak) {
    const QString error =
        flatpakError(QStringLiteral("com.usebottles.bottles"), QStringLiteral("Bottles"));
    if (!error.isEmpty()) {
      setError(error);
      return false;
    }
  }
  if (protonRunner && QStandardPaths::findExecutable(QStringLiteral("umu-run")).isEmpty()) {
    setError(QStringLiteral(
        "umu-launcher is not installed. Install it to launch Battle.net games from Proton."));
    return false;
  }
  if (wineRunner) {
    const QString wine = wineExecutable();
    if (wine.isEmpty()) {
      setError(QStringLiteral("Wine is not installed."));
      return false;
    }
    command = {wine, manageOnly ? QStringList{exe} : QStringList{exe, execArg}};
  } else if (manageOnly && !command.arguments.isEmpty() &&
             command.arguments.constLast().startsWith(QStringLiteral("--exec="))) {
    command.arguments.removeLast();
    if (!command.arguments.isEmpty() && command.arguments.constLast() == QStringLiteral("--")) {
      command.arguments.removeLast();
    }
  }

  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  environment.insert(QStringLiteral("WINEPREFIX"), QDir::cleanPath(prefix));
  if (protonRunner) {
    const bool omarchyStyleProton = QFileInfo(prefix + QStringLiteral("/version")).isFile();
    environment.insert(QStringLiteral("GAMEID"), omarchyStyleProton
                                                       ? QStringLiteral("umu-battlenet")
                                                       : QStringLiteral("0"));
    if (!omarchyStyleProton) {
      environment.insert(QStringLiteral("STEAM_COMPAT_DATA_PATH"),
                         QFileInfo(prefix + QStringLiteral("/..")).absoluteFilePath());
    }
  }
  if (!startCommand(command, !manageOnly, QFileInfo(exe).absolutePath(), environment)) {
    setError(QStringLiteral("Battle.net could not be started. Open Battle.net and try again."));
    return false;
  }
  setError({});
  return true;
}

QString GameLauncher::flatpakError(const QString& appId, const QString& launcherName) const {
  return flatpakAppInstalled(appId)
             ? QString{}
             : QStringLiteral("The %1 Flatpak is not installed.").arg(launcherName);
}

void GameLauncher::setError(const QString& error) {
  if (m_lastError == error) {
    return;
  }
  m_lastError = error;
  emit lastErrorChanged();
}
