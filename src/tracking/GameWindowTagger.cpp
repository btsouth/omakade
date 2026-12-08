#include "tracking/GameWindowTagger.h"

#include "tracking/HyprlandEval.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtDebug>

namespace {
constexpr int kMaxAncestors = 32;
// A failed tag is tried again this many times before it is given up and logged.
constexpr int kMaxRetries = 3;
constexpr int kRetryMs = 1000;
// openwindow arrives as the window maps; a short wait folds a burst into one read.
constexpr int kDebounceMs = 50;

bool hasGameTag(const QJsonArray& tags) {
  // A tag a window rule applied reads "game*"; Omarchy's rules match either form.
  for (const auto& tag : tags)
    if (tag.toString() == QLatin1String("game") || tag.toString() == QLatin1String("game*"))
      return true;
  return false;
}
} // namespace

GameWindowTagger::GameWindowTagger(TrackedGames games, QObject* parent)
    : QObject(parent), m_games(std::move(games)) {
  m_debounce.setSingleShot(true);
  m_debounce.setInterval(kDebounceMs);
  connect(&m_debounce, &QTimer::timeout, this, &GameWindowTagger::scan);
  m_retry.setSingleShot(true);
  m_retry.setInterval(kRetryMs);
  connect(&m_retry, &QTimer::timeout, this, &GameWindowTagger::scan);
  connect(&m_events, &QLocalSocket::connected, this, &GameWindowTagger::scan);
  connect(&m_events, &QLocalSocket::readyRead, this, [this] {
    m_eventBuffer += m_events.readAll();
    if (m_eventBuffer.size() > 65536)
      m_eventBuffer.clear();
    while (m_eventBuffer.contains('\n')) {
      const auto end = m_eventBuffer.indexOf('\n');
      const auto line = m_eventBuffer.left(end);
      const auto event = line.split('>').first();
      m_eventBuffer.remove(0, end + 1);
      if (event == "openwindow")
        m_debounce.start();
      // Hyprland can give a later window a closed window's address.
      if (event == "closewindow")
        forget(QStringLiteral("0x") + QString::fromUtf8(line.mid(line.indexOf(">>") + 2)));
    }
  });
}

bool GameWindowTagger::taggedSource(const QString& source) {
  static const QStringList launchers{QStringLiteral("Steam"), QStringLiteral("Heroic"),
                                     QStringLiteral("Lutris"), QStringLiteral("Faugus"),
                                     QStringLiteral("Epic Games"), QStringLiteral("Demo")};
  return !source.isEmpty() && !launchers.contains(source, Qt::CaseInsensitive) &&
         !source.startsWith(QLatin1String("Xodus"), Qt::CaseInsensitive);
}

QVector<GameWindowTagger::Tracked> GameWindowTagger::trackedForTagging(const QVariantList& games) {
  QVector<Tracked> tracked;
  for (const auto& value : games) {
    const auto game = value.toMap();
    const qint64 pid = game.value(QStringLiteral("pid")).toLongLong();
    const qint64 procStart = game.value(QStringLiteral("procStart"), -1).toLongLong();
    if (pid > 1 && procStart >= 0 && taggedSource(game.value(QStringLiteral("source")).toString()))
      tracked.append({pid, procStart});
  }
  return tracked;
}

QVector<GameWindowTagger::Target>
GameWindowTagger::windowsToTag(const QByteArray& clientsJson, const QVector<Tracked>& tracked,
                               const QVector<ProcessSnapshot>& processes, qint64 ownPid,
                               const QSet<QString>& skip) {
  QVector<Target> targets;
  const auto document = QJsonDocument::fromJson(clientsJson);
  if (tracked.isEmpty() || !document.isArray())
    return targets;
  QHash<qint64, const ProcessSnapshot*> byPid;
  for (const auto& process : processes)
    byPid.insert(process.pid, &process);
  for (const auto& value : document.array()) {
    const auto client = value.toObject();
    const QString address = client.value(QLatin1String("address")).toString();
    const qint64 windowPid = client.value(QLatin1String("pid")).toVariant().toLongLong();
    if (!client.value(QLatin1String("mapped")).toBool() || windowPid <= 1 || windowPid == ownPid ||
        !HyprlandEval::validAddress(address) || skip.contains(address) ||
        hasGameTag(client.value(QLatin1String("tags")).toArray()))
      continue;
    bool owned = false;
    qint64 pid = windowPid;
    for (int depth = 0; pid > 1 && depth < kMaxAncestors && !owned; ++depth) {
      const auto* process = byPid.value(pid);
      if (process == nullptr || (depth == 0 && ProcFs::isLauncherProcess(*process)))
        break;
      for (const auto& game : tracked)
        // The start time tells the tracked process from a later one that reused its pid.
        if (game.pid == pid && game.procStart == process->procStart)
          owned = true;
      pid = process->parentPid;
    }
    if (owned)
      targets.append({address, client.value(QLatin1String("focusHistoryID")).toInt(-1) == 0});
  }
  return targets;
}

QString GameWindowTagger::tagScript(const QString& address) {
  return QStringLiteral("hl.dispatch(hl.dsp.window.tag({ tag = \"+game\", window = %1 }))")
      .arg(HyprlandEval::luaString(QStringLiteral("address:") + address));
}

QString GameWindowTagger::focusScript(const QString& address) {
  return QStringLiteral("hl.dispatch(hl.dsp.focus({ window = %1 }))")
      .arg(HyprlandEval::luaString(QStringLiteral("address:") + address));
}

void GameWindowTagger::gamesChanged() {
  const bool running = !trackedForTagging(m_games()).isEmpty();
  if (!running) {
    stop();
    return;
  }
  if (m_active) {
    m_debounce.start();
    return;
  }
  // Checked on each new run of games, so a Hyprland that gains Lua later is picked up.
  if (!HyprlandEval::available()) {
    if (!m_loggedUnavailable)
      qInfo() << "Game windows are not tagged: Hyprland does not answer hyprctl eval.";
    m_loggedUnavailable = true;
    return;
  }
  m_active = true;
  connectEvents();
  scan();
}

void GameWindowTagger::stop() {
  m_active = false;
  m_events.abort();
  m_eventBuffer.clear();
  m_debounce.stop();
  m_retry.stop();
  m_readFailures = 0;
  m_givenUp.clear();
  m_failures.clear();
}

void GameWindowTagger::connectEvents() {
  const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
  const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
  if (signature.isEmpty() || runtime.isEmpty())
    return;
  m_events.abort();
  m_events.connectToServer(runtime + QStringLiteral("/hypr/") + signature +
                           QStringLiteral("/.socket2.sock"));
}

void GameWindowTagger::scan() {
  if (!m_active)
    return;
  const auto tracked = trackedForTagging(m_games());
  if (tracked.isEmpty())
    return;
  if (m_events.state() == QLocalSocket::UnconnectedState)
    connectEvents();
  QByteArray clients;
  if (!HyprlandEval::run(QStringLiteral("hyprctl"),
                         {QStringLiteral("-j"), QStringLiteral("clients")}, &clients)) {
    // A stalled compositor keeps what was given up and tries again shortly, then waits for
    // the next window.
    if (++m_readFailures <= kMaxRetries)
      m_retry.start();
    else if (m_readFailures == kMaxRetries + 1)
      qWarning() << "Could not read Hyprland's windows to tag games.";
    return;
  }
  m_readFailures = 0;
  // Windows already tagged are skipped by their tag, so only given-up windows are kept here,
  // and only while their address is still in use.
  QSet<QString> present;
  for (const auto& client : QJsonDocument::fromJson(clients).array())
    present.insert(client.toObject().value(QLatin1String("address")).toString());
  for (const auto& address :
       QSet<QString>(m_givenUp) + QSet<QString>(m_failures.keyBegin(), m_failures.keyEnd()))
    if (!present.contains(address))
      forget(address);
  const auto targets = windowsToTag(clients, tracked, ProcFs::listProcesses(),
                                    QCoreApplication::applicationPid(), m_givenUp);
  for (const auto& target : targets)
    tag(target);
}

void GameWindowTagger::forget(const QString& address) {
  m_givenUp.remove(address);
  m_failures.remove(address);
}

void GameWindowTagger::tag(const Target& target) {
  QString error;
  if (!HyprlandEval::eval(tagScript(target.address), &error)) {
    if (++m_failures[target.address] > kMaxRetries) {
      m_givenUp.insert(target.address);
      m_failures.remove(target.address);
      qWarning() << "Could not tag game window" << target.address << error;
    } else {
      m_retry.start();
    }
    return;
  }
  m_failures.remove(target.address);
  if (!target.active)
    return;
  // Omarchy applies its focused-game settings when a window gains focus, which this one
  // already had. Focusing it again runs them; it is still the focused window, so nothing
  // else loses focus. A window that lost focus meanwhile gets them when focused again.
  QByteArray active;
  if (HyprlandEval::run(QStringLiteral("hyprctl"),
                        {QStringLiteral("-j"), QStringLiteral("activewindow")}, &active) &&
      QJsonDocument::fromJson(active).object().value(QLatin1String("address")).toString() ==
          target.address)
    HyprlandEval::eval(focusScript(target.address));
}
