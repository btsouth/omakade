#include "gamemode/LaunchWatch.h"

#include <QCoreApplication>
#include <QtConcurrent>

LaunchWatch::LaunchWatch(GameModeCompositor* compositor, LaunchHold::ProcessLookup lookup,
                         QObject* parent)
    : QObject(parent), m_compositor(compositor),
      m_lookup(lookup ? std::move(lookup) : LaunchHold::ProcessLookup(&LaunchHold::readProcess)) {
  m_poll.setInterval(500);
  connect(&m_poll, &QTimer::timeout, this, &LaunchWatch::scan);
  m_timeout.setSingleShot(true);
  connect(&m_timeout, &QTimer::timeout, this, [this] {
    if (!m_active) return;
    stop();
    emit timedOut();
  });
  connect(&m_scanWatcher, &QFutureWatcher<Scan>::finished, this, &LaunchWatch::finishScan);
}

LaunchWatch::~LaunchWatch() { m_scanWatcher.waitForFinished(); }

bool LaunchWatch::begin(const QVariantMap& game) {
  if (m_active) stop();
  m_scanWatcher.waitForFinished();
  QVector<GameModeHeldWindow> windows;
  if (!m_compositor || !m_compositor->available() || !m_compositor->openWindows(&windows, nullptr))
    return false;
  m_ignored.clear();
  for (const auto& window : std::as_const(windows)) m_ignored.append(window.address);
  ++m_generation;
  m_target = LaunchHold::targetFor(game);
  m_nexus = game.value(QStringLiteral("source")).toString() == QStringLiteral("Xodus Nexus");
  m_active = true;
  m_poll.start();
  const int timeout = game.value(QStringLiteral("timeoutMs")).toInt();
  m_timeout.start(timeout > 0 ? timeout : m_timeoutMs);
  emit changed();
  return true;
}

void LaunchWatch::launched(qint64 pid) {
  if (m_active) m_target.pid = pid;
}

void LaunchWatch::cancel() {
  if (m_active) stop();
}

bool LaunchWatch::focus(const QVariantMap& game) {
  QVector<GameModeHeldWindow> windows;
  if (!m_compositor || !m_compositor->available() || !m_compositor->openWindows(&windows, nullptr))
    return false;
  const LaunchHoldTarget target = LaunchHold::targetFor(game);
  QList<qint64> pids;
  for (const QVariant& pid : game.value(QStringLiteral("pids")).toList())
    if (pid.toLongLong() > 1) pids.append(pid.toLongLong());
  const qint64 owner = QCoreApplication::applicationPid();
  for (const auto& window : std::as_const(windows)) {
    if (window.pid == owner) continue;
    bool ours = LaunchHold::isGameWindow(window, target, m_lookup);
    // A recorded game process, or a window one of them opened.
    qint64 pid = window.pid;
    for (int depth = 0; !ours && pid > 1 && depth < 16; ++depth) {
      if (pids.contains(pid)) ours = true;
      const auto process = m_lookup(pid);
      if (!process) break;
      pid = process->parent;
    }
    if (ours) return m_compositor->focusWindow(window.address);
  }
  return false;
}

void LaunchWatch::stop() {
  m_poll.stop();
  m_timeout.stop();
  m_active = false;
  ++m_generation;
  emit changed();
}

void LaunchWatch::scan() {
  if (!m_active || m_scanWatcher.isRunning()) return;
  m_scanWatcher.setFuture(QtConcurrent::run(
      [compositor = m_compositor, target = m_target, lookup = m_lookup, ignored = m_ignored,
       generation = m_generation, nexus = m_nexus, owner = QCoreApplication::applicationPid()] {
        Scan scan;
        scan.generation = generation;
        QVector<GameModeHeldWindow> windows;
        scan.ok = compositor->openWindows(&windows, nullptr);
        for (const auto& window : std::as_const(windows)) {
          if (ignored.contains(window.address) || window.pid == owner) continue;
          if (LaunchHold::isGameWindow(window, target, lookup)) {
            scan.shown = true;
            break;
          }
          // Nexus's own window, such as a sign-in it asks for, is something to look at
          // too. Wine's other windows, of this game's helpers or another prefix, and
          // unrelated apps opening meanwhile are not.
          if (!nexus) continue;
          const auto process = lookup(window.pid);
          if (process && process->winePrefix.isEmpty() &&
              window.windowClass == QStringLiteral("xodus-nexus")) {
            scan.shown = true;
            break;
          }
        }
        return scan;
      }));
}

void LaunchWatch::finishScan() {
  const Scan scan = m_scanWatcher.result();
  if (!m_active || !scan.ok || scan.generation != m_generation || !scan.shown) return;
  stop();
  emit shown();
}
