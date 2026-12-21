#include "guide/GuidePlugin.h"
#include <array>
#include <QDateTime>
#include <QSaveFile>
#include <QDirIterator>
#include <QCryptographicHash>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QFutureWatcher>
#include <QtConcurrent>

#include <QSet>
#include <unistd.h>

namespace GuidePlugin {
namespace {

QSet<qint64> runningQuickshellPids() {
  QSet<qint64> pids;
  const auto uid = static_cast<uint>(::geteuid());
  QDir proc(QStringLiteral("/proc"));
  for (const QString& entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    bool ok = false;
    const qint64 pid = entry.toLongLong(&ok);
    if (!ok || pid <= 0) continue;
    const QString base = QStringLiteral("/proc/") + entry;
    if (QFileInfo(base).ownerId() != uid) continue;
    QFile comm(base + QStringLiteral("/comm"));
    if (comm.open(QIODevice::ReadOnly) && comm.readAll().trimmed() == "quickshell") {
      pids.insert(pid);
    }
  }
  return pids;
}

QString shellReply(const Paths& paths, const QStringList& arguments, const QProcessEnvironment& environment) {
  const QString program = QStandardPaths::findExecutable(paths.shellProgram, environment.value("PATH").split(':'));
  if (program.isEmpty()) return {};
  QProcess process;
  process.setProcessEnvironment(environment);
  process.start(program, arguments);
  if (!process.waitForFinished(500)) {
    process.kill();
    process.waitForFinished(100);
    return {};
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) return {};
  return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

enum class RestartResult {
  Succeeded,
  RefusedLocked,
  Failed,
};

RestartResult restartShell(const Paths& paths, const QProcessEnvironment& environment) {
  const QString program = QStandardPaths::findExecutable(paths.restartProgram, environment.value("PATH").split(':'));
  if (program.isEmpty()) return RestartResult::Failed;
  const QSet<qint64> beforePids = runningQuickshellPids();
  QProcess process;
  process.setProcessEnvironment(environment);
  process.start(program, {});
  // omarchy-restart-shell enforces its own internal deadlines on teardown, relaunch, and
  // notification recovery. Wait until it exits rather than letting QProcess's destructor send
  // SIGKILL between teardown and relaunch (always invoked off the main thread via ensureAsync).
  const bool finished = process.waitForFinished(-1);
  if (!finished) {
    return RestartResult::Failed;
  }
  if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) {
    return RestartResult::Succeeded;
  }
  const QByteArray stderrBytes = process.readAllStandardError();
  if (stderrBytes.contains("session is locked")) {
    return RestartResult::RefusedLocked;
  }
  // omarchy-restart-shell exits 1 if notifications fail to re-register within 2s after a
  // completed shell restart. Detect the new quickshell instance so we never restart in a loop.
  const QSet<qint64> afterPids = runningQuickshellPids();
  if (!afterPids.isEmpty() && afterPids != beforePids &&
      shellReply(paths, {"shell", "ping"}, environment) == "ok") {
    return RestartResult::Succeeded;
  }
  return RestartResult::Failed;
}

}  // namespace

Paths defaultPaths(const QString& configRoot, const QString& stateRoot, const QString& applicationDir) {
  Paths paths;
  paths.pluginsDir = configRoot + QStringLiteral("/omarchy/plugins");
  paths.shellConfig = configRoot + QStringLiteral("/omarchy/shell.json");
  paths.bundledDir = QDir::cleanPath(applicationDir + QStringLiteral("/../share/omakade/omarchy-plugin"));
  paths.markerPath = stateRoot + QStringLiteral("/omakade/guide-plugin-enabled");
  return paths;
}

static QByteArray fingerprint(const QString& directory) {
  // Every file the shell loads: a changed size or time means a different plugin.
  QCryptographicHash hash(QCryptographicHash::Sha1);
  QDirIterator files(directory, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories |
                     QDirIterator::FollowSymlinks);
  QStringList entries;
  while (files.hasNext()) {
    const QFileInfo file(files.next());
    if (file.path().contains(QStringLiteral("__pycache__"))) continue;
    entries.append(QStringLiteral("%1 %2 %3").arg(file.filePath().mid(directory.size()))
                       .arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch()));
  }
  entries.sort();
  hash.addData(entries.join(QLatin1Char('\n')).toUtf8());
  return hash.result().toHex();
}

namespace {
const std::array<QLatin1StringView, 5> kBarSlots = {
    QLatin1StringView("left"), QLatin1StringView("centerBegin"), QLatin1StringView("center"),
    QLatin1StringView("centerEnd"), QLatin1StringView("right")};

bool presentInBarLayout(const QJsonObject& config) {
  const QJsonObject layout =
      config.value(QStringLiteral("bar")).toObject().value(QStringLiteral("layout")).toObject();
  for (const auto& slot : kBarSlots) {
    for (const QJsonValue& item : layout.value(slot).toArray()) {
      if (item.toObject().value(QStringLiteral("id")).toString() == QLatin1String(kId)) return true;
    }
  }
  return false;
}
}  // namespace

bool usable(const Paths& paths) {
  if (!QFileInfo::exists(paths.pluginsDir + QLatin1Char('/') + kId + QStringLiteral("/manifest.json"))) return false;
  QFile file(paths.shellConfig);
  if (!file.open(QIODevice::ReadOnly)) return false;
  const auto config = QJsonDocument::fromJson(file.readAll()).object();
  for (const auto& entry : config.value("plugins").toArray())
    if (entry.toObject().value("id").toString() == QLatin1String(kId)) return true;
  // Omarchy shell records dual overlay + bar-widget plugins in bar.layout.* when enabled via
  // enablePlugin; treat either plugins[] or any bar.layout section as enabled.
  return presentInBarLayout(config);
}

bool explicitlyDisabled(const Paths& paths) {
  if (!QFileInfo::exists(paths.markerPath)) return false;
  if (!QFileInfo::exists(paths.pluginsDir + QLatin1Char('/') + kId + QStringLiteral("/manifest.json"))) return false;
  QFile file(paths.shellConfig);
  if (!file.open(QIODevice::ReadOnly)) return false;
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
  const QJsonObject config = doc.object();
  for (const auto& entry : config.value("plugins").toArray())
    if (entry.toObject().value("id").toString() == QLatin1String(kId)) return false;
  return !presentInBarLayout(config);
}

bool barWidgetAvailable(const Paths& paths) {
  return usable(paths) && QFileInfo::exists(paths.shellConfig);
}

bool barWidgetEnabled(const Paths& paths) {
  QFile file(paths.shellConfig);
  if (!file.open(QIODevice::ReadOnly)) return false;
  const QJsonObject config = QJsonDocument::fromJson(file.readAll()).object();
  return presentInBarLayout(config);
}

bool setBarWidgetEnabled(const Paths& paths, bool enabled) {
  QFile file(paths.shellConfig);
  if (!file.open(QIODevice::ReadOnly)) return false;
  const QFileDevice::Permissions existingPerms = file.permissions();
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
  file.close();
  if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
  QJsonObject root = doc.object();
  QJsonObject bar = root.value(QStringLiteral("bar")).toObject();
  QJsonObject layout = bar.value(QStringLiteral("layout")).toObject();

  bool changed = false;
  bool present = false;
  for (const auto& slot : kBarSlots) {
    if (!layout.contains(slot)) continue;
    QJsonArray arr = layout.value(slot).toArray();
    QJsonArray filtered;
    for (const QJsonValue& item : arr) {
      if (item.toObject().value(QStringLiteral("id")).toString() == QLatin1String(kId)) {
        present = true;
        if (enabled) filtered.append(item);
        else changed = true;
      } else {
        filtered.append(item);
      }
    }
    if (!enabled) layout.insert(slot, filtered);
  }
  if (enabled && !present) {
    QJsonArray right = layout.value(QStringLiteral("right")).toArray();
    right.prepend(QJsonObject{{QStringLiteral("id"), QLatin1String(kId)}});
    layout.insert(QStringLiteral("right"), right);
    changed = true;
  }
  if (!enabled && present) {
    // Keep the overlay plugin enabled in plugins[] when removing its bar widget so turning off
    // the bar indicator never disables the In-Game Guide overlay.
    QJsonArray plugins = root.value(QStringLiteral("plugins")).toArray();
    bool inPlugins = false;
    for (const QJsonValue& item : plugins) {
      if (item.toObject().value(QStringLiteral("id")).toString() == QLatin1String(kId)) {
        inPlugins = true;
        break;
      }
    }
    if (!inPlugins) {
      plugins.append(QJsonObject{{QStringLiteral("id"), QLatin1String(kId)}});
      root.insert(QStringLiteral("plugins"), plugins);
    }
  }
  if (!changed) return true;
  bar.insert(QStringLiteral("layout"), layout);
  root.insert(QStringLiteral("bar"), bar);

  // Save a one-time backup before modifying the user's Omarchy shell layout.
  const QString backupPath = paths.shellConfig + QStringLiteral(".omakade.bak");
  if (!QFileInfo::exists(backupPath) && !QFile::copy(paths.shellConfig, backupPath)) {
    qWarning("Guide: could not back up %s to %s before updating bar layout",
             qPrintable(paths.shellConfig), qPrintable(backupPath));
    return false;
  }

  QSaveFile out(paths.shellConfig);
  if (!out.open(QIODevice::WriteOnly)) return false;
  if (existingPerms != QFileDevice::Permissions()) out.setPermissions(existingPerms);
  const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
  if (out.write(bytes) != bytes.size() || !out.commit()) return false;
  return true;
}

bool ensure(const Paths& paths, const std::shared_ptr<RetryState>& retry,
            const QProcessEnvironment& environment, const std::function<bool()>& calm) {
  const auto state = retry ? retry : std::make_shared<RetryState>();
  const QString link = paths.pluginsDir + QLatin1Char('/') + kId;
  // lstat semantics: a dangling link or any other occupant belongs to the user.
  if (!QFileInfo(link).isSymLink() && !QFileInfo::exists(link) &&
      QFileInfo::exists(paths.bundledDir + QStringLiteral("/manifest.json"))) {
    QDir().mkpath(paths.pluginsDir);
    if (!QFile::link(paths.bundledDir, link)) qWarning("Guide: could not link %s", qPrintable(link));
  }
  if (!QFileInfo::exists(link + QStringLiteral("/manifest.json"))) {
    if (QFileInfo::exists(paths.markerPath)) ++state->configErrors;
    return false;
  }
  // The shell keeps a plugin's compiled QML until it restarts, even across its own plugin
  // reload. After an upgrade it would go on showing the old guide, so a changed plugin
  // restarts the shell once, here, while nothing is playing.
  const QString loadedPath = paths.markerPath + QStringLiteral(".loaded");
  const QByteArray current = fingerprint(link);
  const auto recordLoaded = [&] {
    QSaveFile loaded(loadedPath);
    if (loaded.open(QIODevice::WriteOnly) && loaded.write(current + '\n') > 0) loaded.commit();
  };
  state->lastLocked = false;
  const auto reloadIfChanged = [&]() -> bool {
    QFile loaded(loadedPath);
    const QByteArray recorded = loaded.open(QIODevice::ReadOnly) ? loaded.readAll().trimmed() : QByteArray{};
    if (recorded == current) return true;
    if (state->reloadAttempts >= 3) return false;
    // Ping failure or non-calm desktop is a safe deferral, not a failed restart attempt.
    if (shellReply(paths, {"shell", "ping"}, environment) != "ok" || (calm && !calm())) return false;
    const RestartResult result = restartShell(paths, environment);
    if (result == RestartResult::Succeeded) {
      recordLoaded();
      return true;
    }
    if (result == RestartResult::RefusedLocked) {
      state->lastLocked = true;
      return false;
    }
    ++state->reloadAttempts;
    return false;
  };
  if (QFileInfo::exists(paths.markerPath)) {
    if (!usable(paths)) {
      if (!explicitlyDisabled(paths)) ++state->configErrors;
      return false;
    }
    return reloadIfChanged();
  }

  // Enabled once. After that, `omarchy plugin disable omakade.guide` stays disabled.
  const bool wasUsable = usable(paths);
  bool enabled = wasUsable || state->pendingBarStrip;
  if (!enabled) {
    if (state->attempts >= 3) return false;
    // An unreachable shell is safe to retry: nothing has been reloaded.
    if (shellReply(paths, {"shell", "ping"}, environment) != "ok") return false;
    if (!state->rescanned) {
      // Reconcile again after the ping, immediately before the only reload.
      if (calm && !calm()) return false;
      state->rescanned = true; // Even a timeout can have performed the reload.
      shellReply(paths, {"shell", "rescanPlugins"}, environment);
    }
    ++state->attempts;
    // The shell answers "unknown" until its rescan has seen the new link, which it does
    // in the background after rescanPlugins returns.
    for (int attempt = 0; attempt < 3 && !enabled; ++attempt) {
      if (attempt > 0) QThread::msleep(100);
      const QString reply = shellReply(paths, {"shell", "enablePlugin", QString::fromLatin1(kId), "{}"}, environment);
      if (reply != QLatin1String("unknown") && reply != QLatin1String("ok")) break;
      enabled = reply == QLatin1String("ok");
    }
    if (enabled) state->pendingBarStrip = true;
  }
  if (enabled) {
    // Omarchy's enablePlugin writes shell.json asynchronously and automatically places dual
    // overlay+bar-widget plugins into bar.layout. Hold pendingBarStrip until shell.json lands
    // and bar removal is confirmed, so a slow write or failed backup never leaves the opt-in
    // bar widget enabled by accident.
    if (state->pendingBarStrip) {
      if (state->barStripAttempts >= 3) return false;
      for (int wait = 0; wait < 20 && !usable(paths); ++wait) QThread::msleep(50);
      if (!usable(paths)) {
        ++state->barStripAttempts;
        return false;
      }
      if (barWidgetEnabled(paths) && !setBarWidgetEnabled(paths, false)) {
        qWarning("Guide: could not keep bar widget opt-in after enabling %s", kId);
        ++state->barStripAttempts;
        return false;
      }
      state->pendingBarStrip = false;
    }
    QDir().mkpath(QFileInfo(paths.markerPath).absolutePath());
    QFile marker(paths.markerPath);
    if (marker.open(QIODevice::WriteOnly)) marker.write("1\n");
    return reloadIfChanged();
  }
  return false;
}

void ensureAsync(const Paths& paths, QObject* owner, std::function<void(bool)> done,
                 const std::shared_ptr<RetryState>& retry, const QProcessEnvironment& environment,
                 const std::function<bool()>& calm) {
  auto* watcher = new QFutureWatcher<bool>(owner);
  QObject::connect(watcher, &QFutureWatcher<bool>::finished, owner, [watcher, done] {
    if (done) done(watcher->result());
    watcher->deleteLater();
  });
  watcher->setFuture(QtConcurrent::run([paths, retry, environment, calm] { return ensure(paths, retry, environment, calm); }));
}

}  // namespace GuidePlugin
