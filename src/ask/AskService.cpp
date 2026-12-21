#include "ask/AskService.h"

#include "tracking/PrivateStorage.h"
#include "tracking/ProcFs.h"
#include "tracking/SessionDatabase.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>

#include <csignal>
#include <sys/prctl.h>
#include <unistd.h>

namespace {
constexpr qsizetype kOutputLimit = 4 * 1024 * 1024;
constexpr qsizetype kErrorLimit = 8 * 1024;
constexpr qint64 kImageLimit = 16 * 1024 * 1024;

bool isOwnedPrivateDir(const QString& path) {
  if (path.isEmpty()) return false;
  const QFileInfo info(path);
  return info.exists() && info.isDir() && !info.isSymLink() &&
         info.ownerId() == static_cast<uint>(::geteuid());
}

// Verify that every existing component from parent -> folder -> shots is a real, user-owned
// directory (never a symlink) and that canonical paths match the expected hierarchy.
bool validDirectoryHierarchy(const QString& rootFolder, bool requireExists) {
  if (rootFolder.isEmpty()) return false;
  const QString cleanRoot = QDir::cleanPath(rootFolder);
  const QFileInfo rootInfo(cleanRoot);
  const QString parentPath = rootInfo.absolutePath();
  if (parentPath.isEmpty() || parentPath == cleanRoot) return false;
  const QFileInfo parentInfo(parentPath);
  if (parentInfo.isSymLink()) return false;
  if (parentInfo.exists()) {
    if (!parentInfo.isDir() || parentInfo.ownerId() != static_cast<uint>(::geteuid())) return false;
  } else if (requireExists) {
    return false;
  }
  // Check one ancestor higher as well (e.g. $XDG_RUNTIME_DIR) if it is a symlink.
  const QFileInfo grandParentInfo(parentInfo.absolutePath());
  if (grandParentInfo.isSymLink()) return false;

  if (rootInfo.isSymLink()) return false;
  if (rootInfo.exists()) {
    if (!rootInfo.isDir() || rootInfo.ownerId() != static_cast<uint>(::geteuid())) return false;
    const QString canonParent = parentInfo.canonicalFilePath();
    const QString canonRoot = rootInfo.canonicalFilePath();
    if (canonParent.isEmpty() || canonRoot != canonParent + QLatin1Char('/') + rootInfo.fileName()) {
      return false;
    }
  } else if (requireExists) {
    return false;
  }
  return true;
}

bool ensurePrivateDir(const QString& path, const QString& rootFolder) {
  if (path.isEmpty() || !validDirectoryHierarchy(rootFolder, false)) return false;
  const QFileInfo info(path);
  if (info.isSymLink()) return false;
  if (!PrivateStorage::makeDirectory(path)) return false;
  return isOwnedPrivateDir(path) && validDirectoryHierarchy(rootFolder, true);
}

bool validShotDirectoryChain(const QString& rootFolder, const QString& shotsDir) {
  if (!validDirectoryHierarchy(rootFolder, true) || !isOwnedPrivateDir(shotsDir)) return false;
  const QString canonRoot = QFileInfo(rootFolder).canonicalFilePath();
  const QString canonShots = QFileInfo(shotsDir).canonicalFilePath();
  return !canonRoot.isEmpty() && !canonShots.isEmpty() &&
         canonShots == canonRoot + QStringLiteral("/shots");
}

bool isGeneratedAskCaptureName(const QString& fileName) {
  static const QRegularExpression pattern(
      QStringLiteral("^ask-[0-9]{8}-[0-9]{6}-[0-9]+\\.jpg$"));
  return pattern.match(fileName).hasMatch();
}

void removeOwnedAskCaptures(const QString& rootFolder, const QString& shotsDir,
                            const QString& keepCanonicalPath = {}) {
  if (!validShotDirectoryChain(rootFolder, shotsDir)) return;
  const QString canonShots = QFileInfo(shotsDir).canonicalFilePath();
  const uint uid = static_cast<uint>(::geteuid());
  const auto entries = QDir(canonShots).entryInfoList(QDir::Files | QDir::NoSymLinks);
  for (const auto& entry : entries) {
    if (entry.isSymLink() || !entry.isFile() || entry.ownerId() != uid) continue;
    if (!isGeneratedAskCaptureName(entry.fileName())) continue;
    const QString canonFile = entry.canonicalFilePath();
    if (canonFile.isEmpty() || !canonFile.startsWith(canonShots + QLatin1Char('/'))) continue;
    if (!keepCanonicalPath.isEmpty() && canonFile == keepCanonicalPath) continue;
    QFile::remove(canonFile);
  }
}

void signalGroup(qint64 group, int signal) {
  if (group > 0) ::kill(pid_t(-group), signal);
}

QString lastLine(const QByteArray& bytes) {
  const auto lines = QString::fromUtf8(bytes).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  return lines.isEmpty() ? QString() : lines.constLast().simplified();
}

QString shortened(QString text) {
  text = text.simplified();
  if (text.size() <= 140) return text;
  return text.left(139) + QChar(0x2026);
}
} // namespace

AskService::AskService(Environment environment, QObject* parent)
    : QObject(parent), m_environment(std::move(environment)) {
  m_deadline.setSingleShot(true);
  connect(&m_deadline, &QTimer::timeout, this, [this] {
    finish({}, QStringLiteral("%1 took too long to answer.").arg(m_agent.name));
  });
  m_shotTtl.setSingleShot(true);
  connect(&m_shotTtl, &QTimer::timeout, this, [this] {
    if (!m_image.isEmpty()) {
      dropImage();
      emit statusChanged();
    }
  });
  if (storageReady() && ensurePrivateDir(m_environment.folder, m_environment.folder) &&
      ensurePrivateDir(shotFolder(), m_environment.folder)) {
    // Purge any leftover screenshot from a prior crashed session on startup, only after the
    // full directory chain is verified private and non-symlinked.
    dropImage();
  }
  reload();
}

AskService::~AskService() { reset(); }

AskService::Environment AskService::defaultEnvironment() {
  Environment environment;
  environment.home = QDir::homePath();
  environment.configPath =
      QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
      QStringLiteral("/omakade/config.toml");
  // Strictly require XDG_RUNTIME_DIR; never fall back to a shared/predictable /tmp path.
  const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
  if (!runtime.isEmpty()) {
    const QFileInfo runtimeInfo(runtime);
    if (runtimeInfo.isDir() && !runtimeInfo.isSymLink() &&
        runtimeInfo.ownerId() == static_cast<uint>(::geteuid())) {
      environment.folder = runtime + QStringLiteral("/omakade/ask");
    }
  }
  environment.process = AskAgent::scrubbedEnvironment(QProcessEnvironment::systemEnvironment());
  environment.alive = [](qint64 pid, qint64 procStart) {
    return ProcFs::processAlive(pid, procStart);
  };
  return environment;
}

QString AskService::Game::formattedContext() const {
  QJsonObject obj;
  auto fmtMinutes = [](int mins) {
    if (mins >= 60) return QStringLiteral("%1h %2m").arg(mins / 60).arg(mins % 60);
    return QStringLiteral("%1m").arg(mins);
  };
  if (totalPlaytimeMinutes > 0) obj.insert(QStringLiteral("totalPlaytime"), fmtMinutes(totalPlaytimeMinutes));
  else if (recordedPlaytimeMinutes > 0)
    obj.insert(QStringLiteral("recordedPlaytime"), fmtMinutes(recordedPlaytimeMinutes));
  if (sessionMinutes > 0) obj.insert(QStringLiteral("sessionPlaytime"), fmtMinutes(sessionMinutes));
  if (achievementsTotal > 0) {
    obj.insert(QStringLiteral("achievementsUnlocked"), achievementsUnlocked);
    obj.insert(QStringLiteral("achievementsTotal"), achievementsTotal);
    if (!recentAchievements.isEmpty()) {
      QJsonArray kept;
      int budget = 900;
      for (const QString& item : recentAchievements) {
        const QString clean = item.simplified().left(140);
        if (clean.isEmpty()) continue;
        if (kept.size() >= 10 || budget - clean.size() < 0) break;
        kept.append(clean);
        budget -= clean.size() + 4;
      }
      if (!kept.isEmpty()) obj.insert(QStringLiteral("recentUnlockedAchievements"), kept);
    }
  }
  if (obj.isEmpty()) return {};
  return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

AskService::Game AskService::gameFrom(const QVariantMap& session, const QVariantMap& metadata) {
  Game game;
  if (session.isEmpty()) return game;
  const auto nonNull = [](const QString& s) { return s.isNull() ? QStringLiteral("") : s; };
  game.pid = session.value(QStringLiteral("pid")).toLongLong();
  game.procStart = session.value(QStringLiteral("procStart")).toLongLong();
  game.source = nonNull(session.value(QStringLiteral("source")).toString().trimmed());
  game.runner = nonNull(
      metadata.value(QStringLiteral("runner"), session.value(QStringLiteral("runner")))
          .toString()
          .trimmed());
  game.appId = nonNull(metadata.value(QStringLiteral("appId")).toString().trimmed());
  game.sessionPath = nonNull(session.value(QStringLiteral("path")).toString().trimmed());
  game.winePrefix = nonNull(session.value(QStringLiteral("winePrefix")).toString().trimmed());
  if (game.appId.isEmpty()) game.appId = game.sessionPath;
  game.title = nonNull(metadata.value(QStringLiteral("title")).toString().trimmed());
  if (game.title.isEmpty() && !session.value(QStringLiteral("nameFromWindowTitle")).toBool()) {
    game.title = nonNull(session.value(QStringLiteral("name")).toString().trimmed());
  }
  for (const auto& key : {QStringLiteral("platform"), QStringLiteral("system")}) {
    const auto value = metadata.value(key);
    if (value.typeId() == QMetaType::QString && !value.toString().trimmed().isEmpty()) {
      game.platform = value.toString().trimmed();
      break;
    }
  }
  const qint64 elapsedSec = session.value(QStringLiteral("elapsedSeconds")).toLongLong();
  if (elapsedSec > 0) game.sessionMinutes = static_cast<int>(elapsedSec / 60);
  const qint64 totalSec = metadata.value(QStringLiteral("playtimeSeconds")).toLongLong();
  if (totalSec > 0) game.totalPlaytimeMinutes = static_cast<int>(totalSec / 60);
  const qint64 recordedSec = metadata.value(QStringLiteral("recordedPlaytimeSeconds")).toLongLong();
  if (recordedSec > 0) game.recordedPlaytimeMinutes = static_cast<int>(recordedSec / 60);
  game.achievementsUnlocked = metadata.value(QStringLiteral("achievementsUnlocked")).toInt();
  game.achievementsTotal = metadata.value(QStringLiteral("achievementsTotal")).toInt();
  game.recentAchievements = metadata.value(QStringLiteral("recentUnlockedAchievements")).toStringList();
  if (game.pid <= 0) return {};
  return game;
}

bool AskService::removeSafeShotFile(const QString& rootFolder, const QString& path) {
  if (rootFolder.isEmpty() || path.isEmpty()) return false;
  const QString shotsDir = rootFolder + QStringLiteral("/shots");
  if (!validShotDirectoryChain(rootFolder, shotsDir)) return false;
  const QString canonShots = QFileInfo(shotsDir).canonicalFilePath();
  const QFileInfo info(path);
  if (!info.exists() || !info.isFile() || info.isSymLink()) return false;
  if (info.ownerId() != static_cast<uint>(::geteuid())) return false;
  if (!isGeneratedAskCaptureName(info.fileName())) return false;
  if (QFileInfo(info.absolutePath()).canonicalFilePath() != canonShots) return false;
  const QString canonFile = info.canonicalFilePath();
  if (canonFile.isEmpty() || !canonFile.startsWith(canonShots + QLatin1Char('/'))) return false;
  return QFile::remove(canonFile);
}

QString AskService::shotFolder() const {
  return m_environment.folder.isEmpty() ? QString{}
                                        : m_environment.folder + QStringLiteral("/shots");
}

bool AskService::storageReady() const {
  if (!validDirectoryHierarchy(m_environment.folder, false)) return false;
  const QFileInfo rootInfo(m_environment.folder);
  const QFileInfo shotsInfo(shotFolder());
  if (shotsInfo.isSymLink()) return false;
  if (shotsInfo.exists() && (!shotsInfo.isDir() ||
                             shotsInfo.ownerId() != static_cast<uint>(::geteuid()))) {
    return false;
  }
  if (rootInfo.exists() && shotsInfo.exists()) {
    const QString canonRoot = rootInfo.canonicalFilePath();
    const QString canonShots = shotsInfo.canonicalFilePath();
    if (canonRoot.isEmpty() || canonShots != canonRoot + QStringLiteral("/shots")) return false;
  }
  return true;
}

void AskService::follow(const Game& game) {
  const bool before = available();
  const auto agent = m_agent;
  reload();
  bool changed = before != available() || agent != m_agent;
  bool gameSwitched = false;
  if (game.pid > 0 && (m_game.pid <= 0 || !game.sameIdentity(m_game))) {
    reset();
    m_game = game;
    changed = true;
    gameSwitched = true;
  } else if (game.pid > 0) {
    // Replace progression fields unconditionally on every authoritative snapshot so deleted or
    // cleared fields never remain stale.
    if (!game.source.isEmpty()) m_game.source = game.source;
    if (!game.runner.isEmpty()) m_game.runner = game.runner;
    if (!game.appId.isEmpty()) m_game.appId = game.appId;
    if (!game.sessionPath.isEmpty()) m_game.sessionPath = game.sessionPath;
    if (!game.winePrefix.isEmpty()) m_game.winePrefix = game.winePrefix;
    if (!game.title.isEmpty()) m_game.title = game.title;
    if (!game.platform.isEmpty()) m_game.platform = game.platform;
    m_game.totalPlaytimeMinutes = game.totalPlaytimeMinutes;
    m_game.recordedPlaytimeMinutes = game.recordedPlaytimeMinutes;
    m_game.sessionMinutes = game.sessionMinutes;
    m_game.achievementsUnlocked = game.achievementsUnlocked;
    m_game.achievementsTotal = game.achievementsTotal;
    m_game.recentAchievements = game.recentAchievements;
  } else if (m_game.pid > 0 && m_environment.alive &&
             !m_environment.alive(m_game.pid, m_game.procStart)) {
    reset();
    m_game = {};
    changed = true;
  }
  if (gameSwitched && available()) emit gameChanged(m_game, m_historyGen);
  if (changed) emit statusChanged();
}

void AskService::clearActiveGame() {
  const bool before = available();
  const auto agent = m_agent;
  const bool hadGame = m_game.pid > 0 || !m_turns.isEmpty() || !m_text.isEmpty() ||
                       !m_pendingQuestion.isEmpty();
  reload();
  bool changed = before != available() || agent != m_agent;
  if (hadGame) {
    reset();
    m_game = {};
    changed = true;
  }
  if (changed) emit statusChanged();
}

void AskService::forceReload() {
  const bool before = available();
  const auto agent = m_agent;
  reload();
  if (before != available() || agent != m_agent) emit statusChanged();
}

void AskService::reload() {
  const bool wasEnabled = m_enabled;
  m_enabled = AskAgent::enabledIn(m_environment.configPath);
  const auto agent = AskAgent::defaultAgent(m_environment.home);
  if (agent != m_agent || !m_enabled) reset();
  m_agent = agent;
  if (wasEnabled && !m_enabled) emit disabled();
}

bool AskService::available() const { return m_enabled && m_agent.supported && storageReady(); }

bool AskService::ask(const QString& mode, const QString& image, const QString& question) {
  const bool lookup = mode == QStringLiteral("lookup");
  const bool followUp = mode == QStringLiteral("followup");
  const bool next = mode == QStringLiteral("next");
  const auto discard = [this, &image] {
    const auto path = acceptedImage(image);
    if (!path.isEmpty() && path != m_image) QFile::remove(path);
  };
  const bool wasAvailable = available();
  reload();
  if (wasAvailable != available()) emit statusChanged();
  if ((!next && !followUp && !lookup) || !available() || m_game.pid <= 0 ||
      m_state == QStringLiteral("thinking")) {
    discard();
    return false;
  }
  if (!ensurePrivateDir(m_environment.folder, m_environment.folder) ||
      !ensurePrivateDir(shotFolder(), m_environment.folder)) {
    discard();
    return false;
  }
  QString cleanQuestion = question;
  cleanQuestion.replace(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]+")), QStringLiteral(" "));
  cleanQuestion = cleanQuestion.simplified().left(400);

  QString earlier;
  QString commandImage;
  if (lookup) {
    discard();
    for (qsizetype i = m_turns.size() - 1; i >= 0; --i) {
      if (m_turns.at(i).role == QStringLiteral("assistant") && !m_turns.at(i).text.isEmpty()) {
        earlier = m_turns.at(i).text;
        break;
      }
    }
    if (earlier.isEmpty() && m_state == QStringLiteral("answer")) earlier = m_text;
    if (!m_agent.canLookUp || earlier.isEmpty()) {
      return false;
    }
    // Reuse the retained screenshot if still valid and within TTL; otherwise search using context.
    commandImage = acceptedImage(m_image);
    m_pendingQuestion = cleanQuestion.isEmpty() ? QStringLiteral("Look it up") : cleanQuestion;
  } else if (followUp) {
    discard();
    if (cleanQuestion.isEmpty()) return false;
    m_pendingQuestion = cleanQuestion;
  } else {
    const auto picture = acceptedImage(image);
    if (picture.isEmpty()) return false;
    removeOwnedAskCaptures(m_environment.folder, shotFolder(), picture);
    m_image = picture;
    commandImage = picture;
    m_pendingQuestion = cleanQuestion.isEmpty() ? QStringLiteral("What now?") : cleanQuestion;
  }

  m_mode = lookup ? AskAgent::Mode::Lookup
                  : (followUp ? AskAgent::Mode::FollowUp : AskAgent::Mode::Next);
  ++m_historyGen;
  m_state = QStringLiteral("thinking");
  m_text.clear();
  m_started = m_environment.now();
  m_at = 0;
  m_output.clear();
  m_errors.clear();
  emit statusChanged();

  const auto path = program();
  if (path.isEmpty()) {
    finish({}, QStringLiteral("%1 isn't installed.").arg(m_agent.name));
    return true;
  }
  QString versionErr;
  if (!verifySupportedCli(path, &versionErr)) {
    finish({}, versionErr);
    return true;
  }
  const auto work = m_environment.folder + QStringLiteral("/work");
  const auto tmpDir = m_environment.folder + QStringLiteral("/tmp");
  if (!ensurePrivateDir(work, m_environment.folder) || !ensurePrivateDir(tmpDir, m_environment.folder)) {
    finish({}, QStringLiteral("Private Ask workspace is unavailable."));
    return true;
  }
  AskAgent::Question q;
  q.title = m_game.title;
  q.platform = m_game.platform;
  q.mode = m_mode;
  q.imagePath = commandImage;
  q.earlier = earlier;
  q.context = m_game.formattedContext();
  q.userQuestion = cleanQuestion;
  q.history = m_turns;
  const auto command = AskAgent::command(m_agent, path, work, q);
  if (command.program.isEmpty()) {
    finish({}, QStringLiteral("The picture of the game could not be read."));
    return true;
  }

  auto* process = new QProcess(this);
  m_process = process;
  QProcessEnvironment childEnv = m_environment.process;
  childEnv.insert(QStringLiteral("TMPDIR"), tmpDir);
  process->setProcessEnvironment(childEnv);
  process->setWorkingDirectory(work);
  process->setProgram(command.program);
  process->setArguments(command.arguments);
  process->setChildProcessModifier([] {
    ::setpgid(0, 0);
    ::prctl(PR_SET_PDEATHSIG, SIGTERM);
  });
  connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
    if (process != m_process) return;
    const QByteArray chunk = process->readAllStandardOutput();
    if (m_output.size() + chunk.size() > kOutputLimit) {
      finish({}, QStringLiteral("%1 output exceeded its limit.").arg(m_agent.name));
      return;
    }
    m_output.append(chunk);
    const AskAgent::Reply reply = AskAgent::read(m_agent, m_output, m_mode);
    if (reply.done) finish(reply, {});
  });
  connect(process, &QProcess::readyReadStandardError, this, [this, process] {
    if (process != m_process) return;
    const QByteArray chunk = process->readAllStandardError();
    if (m_errors.size() < kErrorLimit) m_errors.append(chunk.left(kErrorLimit - m_errors.size()));
  });
  connect(process, &QProcess::finished, this,
          [this, process](int code, QProcess::ExitStatus status) {
            if (process == m_process) {
              const auto error = lastLine(m_errors);
              QString fallback;
              if (status == QProcess::CrashExit) {
                fallback = QStringLiteral("%1 stopped before it answered.").arg(m_agent.name);
              } else if (code != 0 && !error.isEmpty()) {
                fallback =
                    QStringLiteral("%1 couldn't answer: %2").arg(m_agent.name, shortened(error));
              }
              finish(AskAgent::read(m_agent, m_output, m_mode), fallback);
            }
            process->deleteLater();
          });
  connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    if (process == m_process) finish({}, QStringLiteral("%1 couldn't start.").arg(m_agent.name));
    process->deleteLater();
  });
  if (command.input.isEmpty()) process->setStandardInputFile(QProcess::nullDevice());
  process->start();
  if (m_process != process) return true;
  if (!command.input.isEmpty()) {
    process->write(command.input);
    process->closeWriteChannel();
  }
  m_deadline.start(m_environment.timeoutMs);
  return true;
}

void AskService::finish(const AskAgent::Reply& reply, const QString& fallbackError) {
  if (m_state != QStringLiteral("thinking")) return;
  m_deadline.stop();
  const bool succeeded = reply.error.isEmpty() && !reply.answer.isEmpty() && !reply.policyViolation;
  stopProcess(!succeeded);
  // Re-verify Ask consent before committing turns or recording history so disabling Ask
  // while an answer is in flight can never resurrect deleted ask_history.
  if (!AskAgent::enabledIn(m_environment.configPath)) {
    const bool wasEnabled = m_enabled;
    m_enabled = false;
    reset();
    if (wasEnabled) emit disabled();
    emit statusChanged();
    return;
  }
  if (succeeded) {
    m_state = QStringLiteral("answer");
    m_text = reply.answer;
    m_at = m_environment.now();
    const QString userLabel =
        m_pendingQuestion.isEmpty() ? QStringLiteral("What now?") : m_pendingQuestion;
    m_turns.append({QStringLiteral("user"), userLabel});
    m_turns.append({QStringLiteral("assistant"), reply.answer});
    while (m_turns.size() > 12) m_turns.removeFirst();
    const QString modeStr = m_mode == AskAgent::Mode::Lookup     ? QStringLiteral("lookup")
                            : m_mode == AskAgent::Mode::FollowUp ? QStringLiteral("followup")
                                                                 : QStringLiteral("next");
    emit answerRecorded(m_game, userLabel, reply.answer, modeStr);
    // Delete the screenshot immediately unless Claude can follow up with Look it up,
    // and bound any follow-up retention to a strict TTL (default 5 minutes).
    if (!m_agent.canLookUp || m_mode == AskAgent::Mode::Lookup) {
      dropImage();
    } else if (m_mode == AskAgent::Mode::Next && m_environment.shotTtlMs > 0) {
      m_shotTtl.start(m_environment.shotTtlMs);
    }
  } else {
    m_state = QStringLiteral("failed");
    m_text = !reply.error.isEmpty()
                 ? QStringLiteral("%1 couldn't answer: %2").arg(m_agent.name, shortened(reply.error))
             : !fallbackError.isEmpty() ? fallbackError
                                        : QStringLiteral("%1 didn't answer.").arg(m_agent.name);
    // Guarantee screenshot deletion on every failure/timeout/policy-violation path.
    dropImage();
  }
  m_pendingQuestion.clear();
  emit statusChanged();
}

void AskService::clearConversation() {
  const Game current = m_game;
  reset();
  if (!current.source.isEmpty() &&
      (!current.appId.isEmpty() || !current.sessionPath.isEmpty() || !current.winePrefix.isEmpty())) {
    emit conversationCleared(current);
  }
  emit statusChanged();
}

void AskService::setConversationHistory(const Game& game, const QList<AskAgent::Turn>& turns,
                                        quint64 generation) {
  if (!available() || generation != m_historyGen || !m_game.sameIdentity(game) ||
      m_state == QStringLiteral("thinking") || !m_turns.isEmpty() || turns.isEmpty()) {
    return;
  }
  m_turns = turns;
  while (m_turns.size() > 12) m_turns.removeFirst();
  for (qsizetype i = m_turns.size() - 1; i >= 0; --i) {
    if (m_turns.at(i).role == QStringLiteral("assistant") && !m_turns.at(i).text.isEmpty()) {
      m_text = m_turns.at(i).text;
      m_state = QStringLiteral("answer");
      break;
    }
  }
  emit statusChanged();
}

void AskService::stopProcess(bool now) {
  QProcess* process = m_process;
  m_process = nullptr;
  if (!process || process->state() == QProcess::NotRunning) return;
  const auto group = process->processId();
  const int grace = now ? 0 : m_environment.exitGraceMs;
  signalLater(group, SIGTERM, grace);
  signalLater(group, SIGKILL, grace + 1000);
}

void AskService::signalLater(qint64 group, int signal, int delayMs) {
  if (group <= 0) return;
  if (delayMs <= 0) {
    signalGroup(group, signal);
    return;
  }
  QTimer::singleShot(delayMs, this, [group, signal] {
    if (::kill(pid_t(-group), 0) == 0) signalGroup(group, signal);
  });
}

void AskService::reset() {
  ++m_historyGen;
  m_deadline.stop();
  if (m_process) {
    QProcess* process = m_process;
    m_process = nullptr;
    if (process->state() != QProcess::NotRunning) {
      signalGroup(process->processId(), SIGKILL);
      process->waitForFinished(1000);
    }
    process->deleteLater();
  }
  dropImage();
  m_state = QStringLiteral("ready");
  m_mode = AskAgent::Mode::Next;
  m_text.clear();
  m_pendingQuestion.clear();
  m_turns.clear();
  m_started = m_at = 0;
}

void AskService::dropImage() {
  m_shotTtl.stop();
  removeOwnedAskCaptures(m_environment.folder, shotFolder());
  m_image.clear();
}

bool AskService::verifySupportedCli(const QString& programPath, QString* error) {
  const QFileInfo fi(programPath);
  const QString cacheKey = m_agent.id + QChar::Null + fi.canonicalFilePath() + QChar::Null +
                           QString::number(fi.lastModified().toMSecsSinceEpoch());
  if (cacheKey == m_verifiedCliKey) {
    if (!m_verifiedCliOk && error) {
      *error = QStringLiteral("Unsupported %1 CLI version for Ask.").arg(m_agent.name);
    }
    return m_verifiedCliOk;
  }
  QProcess probe;
  probe.setProcessEnvironment(m_environment.process);
  probe.setProgram(programPath);
  probe.setArguments({QStringLiteral("--version")});
  probe.setStandardInputFile(QProcess::nullDevice());
  probe.start();
  if (!probe.waitForFinished(3000) || probe.exitStatus() != QProcess::NormalExit ||
      probe.exitCode() != 0) {
    // Do not cache transient probe failures (timeout or temporary spawn error) so later retries
    // recover automatically.
    if (error) {
      *error = QStringLiteral("Could not verify %1 CLI version.").arg(m_agent.name);
    }
    return false;
  }
  const QString out =
      QString::fromUtf8(probe.readAllStandardOutput() + probe.readAllStandardError()).trimmed();
  const bool ok = AskAgent::supportedVersionOutput(m_agent, out);
  m_verifiedCliKey = cacheKey;
  m_verifiedCliOk = ok;
  if (!ok && error) {
    *error = QStringLiteral("Unsupported %1 CLI version for Ask (%2).")
                 .arg(m_agent.name, shortened(out));
  }
  return ok;
}

QString AskService::acceptedImage(const QString& path) const {
  if (path.isEmpty() || !validShotDirectoryChain(m_environment.folder, shotFolder())) return {};
  const QFileInfo info(path);
  if (info.isSymLink() || !info.isFile() || info.size() <= 0 || info.size() > kImageLimit) {
    return {};
  }
  if (!isGeneratedAskCaptureName(info.fileName())) return {};
  if (info.ownerId() != static_cast<uint>(::geteuid())) return {};
  const QString expectedDir = QFileInfo(shotFolder()).canonicalFilePath();
  if (expectedDir.isEmpty() || info.absoluteDir().canonicalPath() != expectedDir) return {};
  return info.canonicalFilePath();
}

QString AskService::program() const {
  const auto path = m_environment.process.value(QStringLiteral("PATH"));
  const auto folders = path.split(QLatin1Char(':'), Qt::SkipEmptyParts);
  return QStandardPaths::findExecutable(m_agent.id, folders);
}

QJsonObject AskService::guideStatus() const {
  if (!available() || m_game.pid <= 0) return {};
  const QString modeStr = m_mode == AskAgent::Mode::Lookup     ? QStringLiteral("lookup")
                          : m_mode == AskAgent::Mode::FollowUp ? QStringLiteral("followup")
                                                               : QStringLiteral("next");
  QJsonArray turns;
  for (const auto& t : m_turns) {
    turns.append(QJsonObject{{QStringLiteral("role"), t.role}, {QStringLiteral("text"), t.text}});
  }
  const bool hasAnswer = (m_state == QStringLiteral("answer") && !m_text.isEmpty()) || !m_turns.isEmpty();
  QJsonObject status{
      {QStringLiteral("agent"), m_agent.name},
      {QStringLiteral("state"), m_state},
      {QStringLiteral("mode"), modeStr},
      {QStringLiteral("shots"), shotFolder()},
      {QStringLiteral("turnCount"), static_cast<int>(m_turns.size())},
      {QStringLiteral("lookup"), m_agent.canLookUp && m_state != QStringLiteral("thinking") && hasAnswer}};
  if (!turns.isEmpty()) status.insert(QStringLiteral("turns"), turns);
  if (!m_text.isEmpty()) status.insert(QStringLiteral("text"), m_text);
  if (!m_pendingQuestion.isEmpty()) status.insert(QStringLiteral("pendingQuestion"), m_pendingQuestion);
  if (m_started > 0) status.insert(QStringLiteral("started"), m_started);
  if (m_at > 0) status.insert(QStringLiteral("at"), m_at);
  return status;
}
