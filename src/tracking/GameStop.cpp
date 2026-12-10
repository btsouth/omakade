#include "tracking/GameStop.h"

#include <QDir>
#include <QHash>
#include <algorithm>
#include <QSet>

namespace {

// Processes that are never a game: the recorder, the launcher's own window, the
// session's shells. A guard list is a backstop, not the attribution mechanism,
// so it stays short and name-exact.
const QStringList& defaultProtectedBinaries() {
  static const QStringList names = {
      QStringLiteral("omakade"),     QStringLiteral("omakade-sessiond"),
      QStringLiteral("systemd"),     QStringLiteral("init"),
      QStringLiteral("dbus-daemon"), QStringLiteral("sh"),
      QStringLiteral("bash"),        QStringLiteral("zsh"),
      QStringLiteral("fish"),        QStringLiteral("dash"),
  };
  return names;
}

// Windows Path form is how a Wine process reports the game it runs, and Proton
// passes the executable as Z:\home\... . Dropping the drive prefix lets those
// compare against the unix install path the library holds.
QString normalizedPath(const QString& value) {
  QString text = value;
  text.replace(QLatin1Char('\\'), QLatin1Char('/'));
  if (text.size() > 2 && text.at(1) == QLatin1Char(':') && text.at(2) == QLatin1Char('/')) {
    text = text.mid(2);
  }
  return QDir::cleanPath(text);
}

// A root this broad is never one game's install folder or Wine prefix, and
// treating it as one would attribute the whole session to the game.
bool rootIsTooBroad(const QString& root) {
  const QString cleaned = normalizedPath(root);
  static const QStringList neverGameRoots = {
      QStringLiteral("/"),     QStringLiteral("/home"), QStringLiteral("/root"),
      QStringLiteral("/usr"),  QStringLiteral("/var"),  QStringLiteral("/tmp"),
      QStringLiteral("/run"),  QStringLiteral("/boot"), QStringLiteral("/etc"),
      QStringLiteral("/opt"),  QStringLiteral("/dev"),  QStringLiteral("/proc"),
      QStringLiteral("/sys"),
  };
  if (neverGameRoots.contains(cleaned) || cleaned == QDir::homePath()) {
    return true;
  }
  // Directories that hold shared programs rather than one game. Storing one of
  // these as a game's folder is real: a Heroic sideload with no folder_name
  // falls back to the directory of its executable, which is /usr/bin or
  // ~/.local/bin when the entry points at a launcher. Attributing everything
  // running from there would close the session, not the game. A game genuinely
  // installed in a directory called bin is not attributed, which is the safe
  // direction to be wrong in.
  static const QStringList sharedDirectories = {
      QStringLiteral("bin"),     QStringLiteral("sbin"), QStringLiteral("lib"),
      QStringLiteral("lib64"),   QStringLiteral("libexec"), QStringLiteral("include"),
      QStringLiteral("share"),   QStringLiteral("local/bin"), QStringLiteral("local/lib"),
  };
  const QString name = QFileInfo(cleaned).fileName();
  if (sharedDirectories.contains(name)) {
    return true;
  }
  return cleaned.isEmpty();
}

// One game's install folder is a folder. A path that names a program is the
// executable of a game rather than where it lives, which is what a manual entry
// stores: refusing it keeps "everything running from this file's directory" out
// of the plan. A folder that does not exist is left alone here, because the
// library holds paths for games that live on an unmounted disk.
bool rootNamesAProgram(const QString& root) {
  const QString cleaned = normalizedPath(root);
  return !cleaned.isEmpty() && QFileInfo(cleaned).isFile();
}

// True when candidate is root itself or sits under it. Case-sensitive, because
// this is a Linux path check.
bool pathInside(const QString& candidate, const QString& root) {
  if (candidate.isEmpty() || root.isEmpty()) {
    return false;
  }
  const QString path = normalizedPath(candidate);
  QString clean = normalizedPath(root);
  if (clean.isEmpty() || clean == QLatin1String("/")) {
    return false;
  }
  if (path == clean) {
    return true;
  }
  if (!clean.endsWith(QLatin1Char('/'))) {
    clean += QLatin1Char('/');
  }
  return path.startsWith(clean);
}

// Only executable identity or a recognized Wine/Proton executable slot counts.
// Documents passed to editors, file managers or backup tools are not game processes.
bool processInside(const ProcessSnapshot& process, const QString& root) {
  if (pathInside(process.exePath, root)) return true;
  if (process.arguments.isEmpty()) return false;
  const QString runner = QFileInfo(process.exePath).fileName().toLower();
  const QString command = QFileInfo(process.arguments.first()).fileName().toLower();
  QString executable;
  const QStringList wineRunners{QStringLiteral("wine"), QStringLiteral("wine64"),
                                QStringLiteral("wine-preloader"), QStringLiteral("wine64-preloader")};
  if (wineRunners.contains(runner) || (process.exePath.isEmpty() && wineRunners.contains(process.comm.toLower()))) {
    executable = wineRunners.contains(command) ? process.arguments.value(1) : process.arguments.first();
  } else if (command == QStringLiteral("proton") && process.arguments.size() >= 3 &&
             (process.arguments.at(1) == QStringLiteral("run") || process.arguments.at(1) == QStringLiteral("waitforexitandrun"))) {
    executable = process.arguments.at(2);
  }
  if (!executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) return false;
  if (executable.startsWith(QStringLiteral("C:"), Qt::CaseInsensitive) && !process.winePrefix.isEmpty())
    executable = process.winePrefix + QStringLiteral("/drive_c") + normalizedPath(executable);
  return pathInside(executable, root);
}

// Steam's pressure-vessel runtime can hand Proton a host path while Wine sees
// the game under S:\common. Match that form only when the process also carries
// the exact Steam app id and the game's own Proton prefix. The directory
// boundary keeps similarly named games from being attributed to each other.
bool steamContainerGameProcess(const ProcessSnapshot& process, const GameStop::GameIdentity& game,
                               const QStringList& prefixes) {
  if (game.source.compare(QStringLiteral("Steam"), Qt::CaseInsensitive) != 0 ||
      game.appId.isEmpty() || process.steamAppId != game.appId || process.arguments.isEmpty() ||
      process.winePrefix.isEmpty()) {
    return false;
  }
  const QString install = normalizedPath(game.installPath);
  const QString marker = QStringLiteral("/steamapps/common/");
  const qsizetype markerAt = install.lastIndexOf(marker);
  if (markerAt < 0 || install.mid(markerAt + marker.size()).contains(QLatin1Char('/'))) {
    return false;
  }
  const QString folder = install.mid(markerAt + marker.size());
  const QString executable = process.arguments.first();
  if (folder.isEmpty() || !executable.startsWith(QStringLiteral("S:\\"), Qt::CaseInsensitive) ||
      !executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive) ||
      !pathInside(executable, QStringLiteral("/common/") + folder)) {
    return false;
  }
  for (const QString& prefix : prefixes) {
    if (QDir::cleanPath(process.winePrefix) == prefix)
      return true;
  }
  return false;
}

// A game Steam installed lives in steamapps/common/<one folder>. A non-Steam shortcut has
// no install folder: the library stores its StartDir, a working directory that is often
// shared (~/Games, /opt/Heroic, an emulator's folder, even an installed game's own folder),
// and an empty one resolves to steamapps/common itself. Neither is one game's folder.
// Steam gives every shortcut a 32-bit ID with the high bit set, so that ID alone says the
// folder is not the game's. A store game can have no folder of its own either: a manifest
// with an empty installdir resolves to steamapps/common itself. Either way only what Steam
// started for the game is attributed, never everything running from the folder.
bool steamShortcutId(const QString& appId) {
  bool numeric = false;
  const quint64 id = appId.toULongLong(&numeric);
  return numeric && id > 0 && id <= 0xFFFFFFFFull && (id & 0x80000000ull) != 0;
}

bool steamShortcutFolder(const GameStop::GameIdentity& game) {
  if (game.source.compare(QStringLiteral("Steam"), Qt::CaseInsensitive) != 0 ||
      game.installPath.isEmpty()) {
    return false;
  }
  if (steamShortcutId(game.appId)) {
    return true;
  }
  const QString install = normalizedPath(game.installPath);
  const QString marker = QStringLiteral("/steamapps/common/");
  const qsizetype markerAt = install.lastIndexOf(marker);
  if (markerAt < 0) {
    return true;
  }
  const QString folder = install.mid(markerAt + marker.size());
  return folder.isEmpty() || folder.contains(QLatin1Char('/'));
}

bool pathMatchesAny(const QString& path, const QStringList& candidates) {
  const QString target = normalizedPath(path);
  for (const QString& candidate : candidates) {
    if (!candidate.isEmpty() && normalizedPath(candidate) == target) {
      return true;
    }
  }
  return false;
}

QString processKey(qint64 pid, qint64 procStart) {
  return QStringLiteral("%1:%2").arg(pid).arg(procStart);
}

QString processLabel(const ProcessSnapshot& process) {
  const QString name = process.comm.isEmpty() ? QStringLiteral("process") : process.comm;
  return QStringLiteral("%1 (pid %2)").arg(name).arg(process.pid);
}

} // namespace

namespace GameStop {

int Plan::processTargets() const {
  int count = 0;
  for (const Target& target : targets) {
    if (target.kind == TargetKind::TerminateProcess) {
      ++count;
    }
  }
  return count;
}

int Plan::scopeTargets() const {
  return static_cast<int>(targets.size()) - processTargets();
}

Guards defaultGuards() {
  Guards guards;
  guards.protectedBinaries = defaultProtectedBinaries();
  return guards;
}

Plan plan(const GameIdentity& game, const QVector<ProcessSnapshot>& processes,
          const ProcessProfileSet& profiles, const Guards& guards,
          const QVector<SessionMatch>* emulatorMatches) {
  Plan result;

  QVector<qint64> protectedPids = guards.protectedPids;
  if (!protectedPids.contains(1)) {
    protectedPids.append(1);
  }
  QStringList protectedBinaries = guards.protectedBinaries;
  for (const QString& name : defaultProtectedBinaries()) {
    if (!protectedBinaries.contains(name, Qt::CaseInsensitive)) {
      protectedBinaries.append(name);
    }
  }
  const auto isProtected = [&protectedPids, &protectedBinaries](const ProcessSnapshot& process) {
    if (protectedPids.contains(process.pid)) {
      return true;
    }
    for (const QString& name : protectedBinaries) {
      if (process.comm.compare(name, Qt::CaseInsensitive) == 0) {
        return true;
      }
    }
    return false;
  };
  const auto skipProcess = [&result](const ProcessSnapshot& process, SkipReason reason,
                                     const QString& detail) {
    Skipped skipped;
    skipped.pid = process.pid;
    skipped.procStart = process.procStart;
    skipped.comm = process.comm;
    skipped.reason = reason;
    skipped.detail = detail;
    result.skipped.append(skipped);
  };

  QSet<QString> claimed;
  const auto addOneTarget = [&result, &claimed](const ProcessSnapshot& process,
                                                Confidence confidence, const QString& reason) {
    const QString key = processKey(process.pid, process.procStart);
    if (claimed.contains(key)) {
      return;
    }
    claimed.insert(key);
    Target target;
    target.kind = TargetKind::TerminateProcess;
    target.confidence = confidence;
    target.pid = process.pid;
    target.procStart = process.procStart;
    target.comm = process.comm;
    target.label = processLabel(process);
    target.reason = reason;
    result.targets.append(target);
  };
  QHash<qint64, qsizetype> indexByPid;
  QHash<qint64, QVector<qint64>> childrenByParent;
  indexByPid.reserve(processes.size());
  for (qsizetype index = 0; index < processes.size(); ++index) {
    const auto& process = processes.at(index);
    indexByPid.insert(process.pid, index);
    if (process.parentPid > 0 && process.parentPid != process.pid)
      childrenByParent[process.parentPid].append(process.pid);
  }
  const auto treeIndices = [&](qint64 root) {
    QSet<qint64> visited{root};
    QVector<qint64> pending{root};
    QVector<qsizetype> indices;
    while (!pending.isEmpty()) {
      const qint64 pid = pending.takeLast();
      const auto index = indexByPid.constFind(pid);
      if (index != indexByPid.cend()) indices.append(*index);
      const auto children = childrenByParent.constFind(pid);
      if (children == childrenByParent.cend()) continue;
      for (qint64 child : *children) {
        if (visited.contains(child)) continue;
        visited.insert(child);
        pending.append(child);
      }
    }
    // Preserve snapshot order in the resulting stop plan.
    std::sort(indices.begin(), indices.end());
    return indices;
  };

  // Gamescope ignores a polite stop, and a game whose Gamescope goes first can abort, but
  // Gamescope closes by itself once its game has. So the game inside it is asked to stop.
  const auto addProcessTarget = [&](const ProcessSnapshot& process, Confidence confidence,
                                    const QString& reason) {
    if (ProcFs::isGamescope(process)) {
      bool inside = false;
      for (qsizetype index : treeIndices(process.pid)) {
        const auto& member = processes.at(index);
        if (ProcFs::isGamescopeHelper(member) || isProtected(member))
          continue;
        addOneTarget(member, confidence,
                     reason + QStringLiteral(" It runs in Gamescope, which closes once it has."));
        inside = true;
      }
      if (inside) return;
    }
    addOneTarget(process, confidence, reason);
  };

  const auto processByPid = [&](qint64 pid) -> const ProcessSnapshot* {
    const auto index = indexByPid.constFind(pid);
    return index == indexByPid.cend() ? nullptr : &processes.at(*index);
  };

  // 1. What Omakade started itself. The start time is the whole safety story: a
  //    pid alone can have been reused, and then it names somebody else.
  for (const OwnedProcess& owned : game.ownedProcesses) {
    if (owned.pid <= 0) {
      continue;
    }
    const ProcessSnapshot* live = nullptr;
    const ProcessSnapshot* reused = nullptr;
    for (const ProcessSnapshot& process : processes) {
      if (process.pid != owned.pid) {
        continue;
      }
      if (process.procStart == owned.procStart) {
        live = &process;
        break;
      }
      reused = &process;
    }
    if (live == nullptr) {
      if (reused != nullptr) {
        skipProcess(*reused, SkipReason::RecycledPid,
                    QStringLiteral("pid %1 is running as %2 with start time %3, not the process "
                                   "Omakade started at %4.")
                        .arg(owned.pid)
                        .arg(reused->comm)
                        .arg(reused->procStart)
                        .arg(owned.procStart));
      }
      continue;
    }
    if (isProtected(*live)) {
      skipProcess(*live, SkipReason::Protected,
                  QStringLiteral("on the never-signal list, so a tracked pid pointing at it is "
                                 "refused"));
      continue;
    }
    addProcessTarget(*live, Confidence::Exact,
                     QStringLiteral("Omakade started this process and it is still running."));
  }

  // 2. Wine prefixes. The prefix is identity we already hold, so it needs no
  //    matching, and it takes the whole process tree the reported complaint is
  //    about. A prefix with nothing running is a no-op when it is applied.
  QStringList prefixes;
  for (const QString& prefix : game.winePrefixes) {
    const QString cleaned = QDir::cleanPath(prefix);
    if (cleaned.isEmpty() || cleaned == QStringLiteral(".") || prefixes.contains(cleaned)) {
      continue;
    }
    if (!cleaned.startsWith(QLatin1Char('/'))) {
      // A prefix reaches wineserver as an environment value, and a relative one
      // would be resolved against whatever directory Omakade happens to be in.
      // A literal "~" is a relative path too, since nothing here expands it.
      result.notes.append(QStringLiteral("%1 is not an absolute path, so it is not used as a Wine "
                                         "prefix.").arg(prefix));
      continue;
    }
    if (rootIsTooBroad(cleaned)) {
      result.notes.append(QStringLiteral("%1 is not a Wine prefix one game owns, so it is left "
                                         "alone.").arg(cleaned));
      continue;
    }
    prefixes.append(cleaned);
  }
  // 4. Emulator sessions: the profile data that already drives playtime
  //    tracking names the process, and the content path names the game.
  if (!game.emulator.isEmpty() || !game.gamePaths.isEmpty()) {
    if (game.gamePaths.isEmpty()) {
      result.notes.append(QStringLiteral("This game has no recorded content path, so an emulator "
                                         "process cannot be claimed for it."));
    } else {
      // A library-wide preview shares one match result from this exact snapshot.
      // Resolving executable paths again for every ROM made that preview quadratic.
      const auto matches = emulatorMatches ? *emulatorMatches : ProcessMatcher::match(processes, profiles);
      for (const SessionMatch& match : matches) {
        if (!pathMatchesAny(match.gamePath, game.gamePaths)) {
          continue;
        }
        const ProcessSnapshot* process = processByPid(match.pid);
        if (process == nullptr || process->procStart != match.procStart) {
          continue;
        }
        if (isProtected(*process)) {
          skipProcess(*process, SkipReason::Protected,
                      QStringLiteral("matched this game's content but is on the never-signal list"));
          continue;
        }
        addProcessTarget(*process, Confidence::Exact,
                         QStringLiteral("Running this game's content (%1).").arg(match.gamePath));
      }
    }
  }

  // 5. Anything running from the game's install folder. This is the rung that
  //    spans a launcher handoff, where Omakade owns no pid of its own.
  if (steamShortcutFolder(game)) {
    // Steam starts a shortcut under its own reaper, which names the shortcut and keeps
    // every process of the launch in its tree. That is identity; the folder is not.
    const bool shortcut = steamShortcutId(game.appId);
    const QString owner = shortcut ? QStringLiteral("shortcut") : QStringLiteral("game");
    result.notes.append(
        shortcut ? QStringLiteral("This is a non-Steam shortcut and %1 is its working "
                                  "folder, which other programs can share, so only what "
                                  "Steam started for it is attributed.")
                       .arg(game.installPath)
                 : QStringLiteral("Steam lists %1 as this game's folder, which is not one "
                                  "game's own, so only what Steam started for it is attributed.")
                       .arg(game.installPath));
    for (const ProcessSnapshot& reaper : processes) {
      if (game.appId.isEmpty() ||
          ProcessMatcher::steamLaunchAppId(reaper.arguments) != game.appId) {
        continue;
      }
      for (qsizetype index : treeIndices(reaper.pid)) {
        const auto& process = processes.at(index);
        // The reaper is Steam's and ends by itself once its tree is gone.
        if (process.pid == reaper.pid) {
          continue;
        }
        if (isProtected(process)) {
          skipProcess(process, SkipReason::Protected,
                      QStringLiteral("started by Steam for this %1 but is on the "
                                     "never-signal list").arg(owner));
          continue;
        }
        addProcessTarget(process, Confidence::Good,
                         QStringLiteral("Started by Steam for this %1 (app %2).").arg(owner, game.appId));
      }
    }
  } else if (!game.installPath.isEmpty() && rootIsTooBroad(game.installPath)) {
    result.notes.append(QStringLiteral("This game's install folder is %1, a shared system folder, "
                                       "so no process is attributed to it.").arg(game.installPath));
  } else if (!game.installPath.isEmpty() && rootNamesAProgram(game.installPath)) {
    result.notes.append(QStringLiteral("This game's install path is %1, the program itself rather "
                                       "than a folder, so no process is attributed to it.")
                            .arg(game.installPath));
  } else if (!game.installPath.isEmpty()) {
    for (const ProcessSnapshot& process : processes) {
      if (!processInside(process, game.installPath) &&
          !steamContainerGameProcess(process, game, prefixes)) {
        continue;
      }
      if (isProtected(process)) {
        skipProcess(process, SkipReason::Protected,
                    QStringLiteral("runs from the game's install folder but is on the "
                                   "never-signal list"));
        continue;
      }
      addProcessTarget(process, Confidence::Good,
                       QStringLiteral("Running from the game's install folder (%1).").arg(game.installPath));
    }
  }

  // Promote positively attributed game processes to an explicitly described scope.
  // Merely having a prefix or a Flatpak installation never means a game is running.
  const QVector<Target> directTargets = result.targets;
  QSet<QString> scoped;
  for (const Target& direct : directTargets) {
    const ProcessSnapshot* anchor = processByPid(direct.pid);
    if (anchor == nullptr) continue;
    Target scope;
    QString key;
    if (game.flatpak && !game.flatpakAppId.isEmpty() && anchor->flatpakAppId == game.flatpakAppId) {
      scope.kind = TargetKind::FlatpakApp; scope.appId = game.flatpakAppId;
      key = QStringLiteral("flatpak:") + scope.appId;
      scope.label = QStringLiteral("flatpak app %1").arg(scope.appId);
      scope.reason = QStringLiteral("Closes all applications sharing this sandbox.");
    } else {
      for (const QString& prefix : prefixes) {
        if (!anchor->winePrefix.isEmpty() && QDir::cleanPath(anchor->winePrefix) == prefix) {
          scope.kind = TargetKind::WinePrefix; scope.prefix = prefix;
          key = QStringLiteral("wine:") + prefix;
          scope.label = QStringLiteral("Wine prefix %1").arg(prefix);
          scope.reason = QStringLiteral("Closes the game and any launcher sharing this Wine prefix.");
          break;
        }
      }
    }
    if (key.isEmpty() || scoped.contains(key)) continue;
    scoped.insert(key);
    scope.confidence = Confidence::Exact;
    for (const ProcessSnapshot& process : processes) {
      const bool member = scope.kind == TargetKind::FlatpakApp
                              ? process.flatpakAppId == scope.appId
                              : !process.winePrefix.isEmpty() && QDir::cleanPath(process.winePrefix) == scope.prefix;
      if (member && process.procStart > 0 && !isProtected(process))
        scope.witnesses.append({process.pid, process.procStart});
    }
    // Do not hide a protected process inside a broad scope.
    bool protectedMember = false;
    for (const ProcessSnapshot& process : processes) {
      const bool member = scope.kind == TargetKind::FlatpakApp
                              ? process.flatpakAppId == scope.appId
                              : !process.winePrefix.isEmpty() && QDir::cleanPath(process.winePrefix) == scope.prefix;
      protectedMember |= member && isProtected(process);
    }
    if (scope.witnesses.isEmpty() || protectedMember) continue;
    for (qsizetype i = result.targets.size(); i-- > 0;) {
      const Target& target = result.targets.at(i);
      if (target.kind != TargetKind::TerminateProcess) continue;
      for (const OwnedProcess& member : scope.witnesses) {
        if (target.pid == member.pid && target.procStart == member.procStart) {
          const auto* process = processByPid(target.pid);
          if (process) skipProcess(*process, SkipReason::CoveredByPrefix, QStringLiteral("covered by the verified scope"));
          result.targets.removeAt(i); break;
        }
      }
    }
    result.targets.append(scope);
  }

  if (result.targets.isEmpty() && result.skipped.isEmpty()) {
    result.notes.append(QStringLiteral("Nothing attributable to this game is running."));
  }
  if (!result.targets.isEmpty()) {
    result.notes.append(QStringLiteral("Processes started outside this game's prefix and install "
                                       "folder, anti-cheat services in particular, cannot be "
                                       "attributed and are left alone."));
  }
  return result;
}

QString describe(const Target& target) {
  switch (target.kind) {
  case TargetKind::WinePrefix:
    return QStringLiteral("Close every process in the Wine prefix %1, including shared launchers").arg(target.prefix);
  case TargetKind::FlatpakApp:
    return QStringLiteral("Close the flatpak app %1, including other games in this sandbox").arg(target.appId);
  case TargetKind::TerminateProcess:
    break;
  }
  return QStringLiteral("Close %1").arg(target.label);
}

QStringList describe(const Plan& plan) {
  QStringList lines;
  lines.reserve(plan.targets.size());
  for (const Target& target : plan.targets) {
    lines.append(describe(target));
  }
  return lines;
}

} // namespace GameStop
