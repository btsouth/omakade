#include "gamemode/GameModeDesktop.h"
#include <QHash>
#include "tracking/HyprlandEval.h"
#include "tracking/ProcFs.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <csignal>
#include <fcntl.h>
#include <limits>
#include <sys/wait.h>
#include <unistd.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {
using HyprlandEval::run;

void setError(QString* error, const QString& text) {
  if (error != nullptr) {
    *error = text;
  }
}

QString heldFocusScript() {
  // This is a dynamic property of the hidden workspace, so a game or a sign-in
  // regains its normal activation behaviour as soon as it is moved out. Static
  // suppress_event flags would remain on the window after the hold ended.
  // Empty effects do not clear an existing named rule's static suppression.
  // Retire the old rules and use fresh names for routing future windows.
  return QStringLiteral("hl.window_rule({ name = \"omakade-launch-hold\", enabled = false })\n"
                        "hl.window_rule({ name = \"omakade-steam-hold\", enabled = false })\n"
                        "hl.window_rule({ name = \"omakade-held-focus\", "
                        "match = { workspace = %1 }, focus_on_activate = false })\n")
      .arg(HyprlandGameModeCompositor::luaString(
          HyprlandGameModeCompositor::launchHoldWorkspace()));
}
} // namespace

bool HyprlandGameModeCompositor::available() {
  int known = m_available.load();
  if (known < 0) {
    const bool usable = HyprlandEval::available();
    known = usable ? 1 : 0;
    m_available.store(known);
  }
  return known == 1;
}

QString HyprlandGameModeCompositor::workspaceSelector(const QJsonObject& workspace) {
  const QString name = workspace.value(QLatin1String("name")).toString();
  const int id = workspace.value(QLatin1String("id")).toInt();
  if (name.isEmpty()) {
    return {};
  }
  if (id > 0) {
    return QString::number(id);
  }
  if (name.startsWith(QLatin1String("special"))) {
    return name;
  }
  return QStringLiteral("name:") + name;
}

QVector<GameModeOutput> HyprlandGameModeCompositor::parseOutputs(const QByteArray& json,
                                                                 QString* error) {
  QVector<GameModeOutput> outputs;
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
    setError(error, parseError.errorString());
    return outputs;
  }
  for (const QJsonValue& value : document.array()) {
    const QJsonObject monitor = value.toObject();
    GameModeOutput output;
    output.name = monitor.value(QLatin1String("name")).toString();
    if (output.name.isEmpty()) {
      continue;
    }
    output.id = monitor.value(QLatin1String("id")).toInt(-1);
    output.description = monitor.value(QLatin1String("description")).toString();
    output.enabled = !monitor.value(QLatin1String("disabled")).toBool();
    output.poweredOn = monitor.value(QLatin1String("dpmsStatus")).toBool(true);
    output.focused = monitor.value(QLatin1String("focused")).toBool();
    output.width = monitor.value(QLatin1String("width")).toInt();
    output.height = monitor.value(QLatin1String("height")).toInt();
    output.scale = monitor.value(QLatin1String("scale")).toDouble(1.0);
    if (output.enabled) {
      output.workspace =
          workspaceSelector(monitor.value(QLatin1String("activeWorkspace")).toObject());
    }
    outputs.append(output);
  }
  return outputs;
}

QString HyprlandGameModeCompositor::placeholderTitle() {
  return QStringLiteral("Omakade Game Mode Placeholder");
}

GameModeWindow HyprlandGameModeCompositor::parseWindow(const QByteArray& clientsJson,
                                                       const QVector<GameModeOutput>& outputs,
                                                       qint64 pid, bool placeholder) {
  GameModeWindow fallback;
  const QJsonDocument document = QJsonDocument::fromJson(clientsJson);
  if (pid <= 0 || !document.isArray()) {
    return fallback;
  }
  for (const QJsonValue& value : document.array()) {
    const QJsonObject client = value.toObject();
    if (client.value(QLatin1String("pid")).toVariant().toLongLong() != pid ||
        !client.value(QLatin1String("mapped")).toBool()) {
      continue;
    }
    // Qt adds the application name to the title, so it is matched by its start.
    if (client.value(QLatin1String("title")).toString().startsWith(placeholderTitle()) !=
        placeholder) {
      continue;
    }
    GameModeWindow window;
    window.address = client.value(QLatin1String("address")).toString();
    if (!validAddress(window.address)) {
      continue;
    }
    window.floating = client.value(QLatin1String("floating")).toBool();
    window.fullscreenMode = client.value(QLatin1String("fullscreen")).toInt();
    window.fullscreenClient = client.value(QLatin1String("fullscreenClient")).toInt();
    window.fullscreen = window.fullscreenMode != 0;
    window.workspace = workspaceSelector(client.value(QLatin1String("workspace")).toObject());
    const int monitor = client.value(QLatin1String("monitor")).toInt(-1);
    for (const GameModeOutput& output : outputs) {
      if (output.id == monitor) {
        window.output = output.name;
      }
    }
    if (client.value(QLatin1String("class")).toString().endsWith(QLatin1String("Omakade"))) {
      return window;
    }
    if (!fallback.valid()) {
      fallback = window;
    }
  }
  return fallback;
}

QString HyprlandGameModeCompositor::luaString(const QString& value) {
  return HyprlandEval::luaString(value);
}

bool HyprlandGameModeCompositor::validAddress(const QString& address) {
  return HyprlandEval::validAddress(address);
}

QString HyprlandGameModeCompositor::outputScript(const QString& name, bool enabled) {
  // Only the disabled flag is set, so a mode, position and scale the user configured for
  // this output stay as they are.
  return QStringLiteral("hl.monitor({ output = %1, disabled = %2 })")
      .arg(luaString(name), enabled ? QStringLiteral("false") : QStringLiteral("true"));
}

QString HyprlandGameModeCompositor::holdScript() {
  // A named rule replaces itself, so entering Game Mode again does not stack copies.
  // Hyprland matches the whole title, and Qt adds the application name after it.
  return QStringLiteral("hl.window_rule({ name = \"omakade-game-mode-placeholder\", "
                        "match = { title = %1 }, workspace = \"special:omakade silent\" })")
      .arg(luaString(QLatin1Char('^') + placeholderTitle() + QStringLiteral(".*")));
}

QString HyprlandGameModeCompositor::openTitle() {
  return QStringLiteral("Omakade Game Mode Opening");
}

QString HyprlandGameModeCompositor::openScript(const QString& workspace, const QString& output) {
  // Rules apply when a window maps: Hyprland creates the window on the workspace and
  // switches to it in one step, so the desktop never retiles around a half-size root.
  // Only a root shown for Game Mode carries this initial title.
  // luaString escapes the regex's backslashes; Lua rejects a bare "\." escape.
  const QString match = QStringLiteral("match = { class = %1, initial_title = %2 }")
                            .arg(luaString(QStringLiteral("^io\\.github\\.tsouth89\\.Omakade$")),
                                 luaString(QLatin1Char('^') + openTitle() + QStringLiteral(".*")));
  if (workspace.isEmpty())
    return QStringLiteral("hl.window_rule({ name = \"omakade-game-mode-open\", %1, enabled = false })")
        .arg(match);
  // Focusing the output first makes the workspace open there, not wherever focus was.
  // Never float the root: a floating library that leaves fullscreen draws over the game.
  // Say so outright: re-registering a named rule keeps effects it no longer lists, so a
  // rule registered by an earlier build would otherwise keep floating it.
  return QStringLiteral("hl.window_rule({ name = \"omakade-game-mode-open\", %1, workspace = %2, "
                        "float = false, fullscreen = true, no_anim = true })\n"
                        "hl.dispatch(hl.dsp.focus({ monitor = %3 }))")
      .arg(match, luaString(workspace), luaString(output));
}

QString HyprlandGameModeCompositor::placeScript(const QString& address, const QString& workspace,
                                                const QString& output, const QString& placeholder) {
  const QString window = luaString(QStringLiteral("address:") + address);
  // Trading places puts the placeholder in the window's node of the layout tree, so the
  // other windows keep their size and position while the window is away.
  const QString trade =
      placeholder.isEmpty()
          ? QString{}
          : QStringLiteral("hl.dispatch(hl.dsp.window.fullscreen_state({ window = %1, internal = "
                           "0, client = 0 }))\n"
                           "hl.dispatch(hl.dsp.window.swap({ window = %1, target = %2 }))\n")
                .arg(window, luaString(QStringLiteral("address:") + placeholder));
  // Focusing the output first makes a new workspace open there, not wherever focus was.
  // Finish the placeholder trade and fullscreen in one compositor transaction before
  // exposing the window, rather than waiting for the GUI completion callback.
  return trade + QStringLiteral("hl.dispatch(hl.dsp.focus({ monitor = %1 }))\n"
                                "hl.dispatch(hl.dsp.window.move({ window = %2, workspace = %3, follow = false }))\n"
                                "hl.dispatch(hl.dsp.window.fullscreen_state({ window = %2, internal = 2, client = 2 }))\n"
                                "hl.dispatch(hl.dsp.focus({ window = %2 }))")
                     .arg(luaString(output), window, luaString(workspace));
}

QString HyprlandGameModeCompositor::tradeScript(const QString& address,
                                                const QString& placeholder) {
  const QString window = luaString(QStringLiteral("address:") + address);
  // Hyprland refuses to swap a fullscreen window, and Couch Mode is fullscreen.
  return QStringLiteral(
             "hl.dispatch(hl.dsp.window.fullscreen_state({ window = %1, internal = 0, client = 0 "
             "}))\n"
             "hl.dispatch(hl.dsp.window.swap({ window = %1, target = %2 }))")
      .arg(window, luaString(QStringLiteral("address:") + placeholder));
}

QString HyprlandGameModeCompositor::returnScript(const QString& address, const QString& workspace) {
  return QStringLiteral(
             "hl.dispatch(hl.dsp.window.move({ window = %1, workspace = %2, follow = false }))")
      .arg(luaString(QStringLiteral("address:") + address), luaString(workspace));
}

bool HyprlandGameModeCompositor::eval(const QString& script, QString* error) {
  return HyprlandEval::eval(script, error);
}

QVector<GameModeOutput> HyprlandGameModeCompositor::outputs(QString* error) {
  QByteArray json;
  if (!HyprlandEval::command({"-j", "monitors", "all"}, &json)) {
    setError(error, QStringLiteral("hyprctl did not answer"));
    return {};
  }
  return parseOutputs(json, error);
}

bool HyprlandGameModeCompositor::setOutputEnabled(const QString& name, bool enabled,
                                                  QString* error) {
  return !name.isEmpty() && eval(outputScript(name, enabled), error);
}

GameModeWindow HyprlandGameModeCompositor::windowForPid(qint64 pid) {
  QByteArray clients;
  if (!HyprlandEval::command({"-j", "clients"}, &clients)) {
    return {};
  }
  return parseWindow(clients, outputs(), pid);
}

void HyprlandGameModeCompositor::sessionWindows(qint64 pid, GameModeWindow* window,
                                                GameModeWindow* placeholder) {
  QByteArray clients;
  if (!HyprlandEval::command({"-j", "clients"}, &clients)) return;
  *window = parseWindow(clients, outputs(), pid);
  *placeholder = parseWindow(clients, {}, pid, true);
}

int HyprlandGameModeCompositor::otherWindowsOn(const QString& workspace, qint64 pid) {
  return otherWindowAddressesOn(workspace, pid).size();
}

QStringList HyprlandGameModeCompositor::otherWindowAddressesOn(const QString& workspace,
                                                               qint64 pid) {
  QByteArray clients;
  if (!HyprlandEval::command({"-j", "clients"}, &clients)) {
    return {};
  }
  return otherWindowAddresses(clients, workspace, pid);
}

QStringList HyprlandGameModeCompositor::otherWindowAddresses(const QByteArray& clientsJson,
                                                             const QString& workspace, qint64 pid) {
  QStringList addresses;
  for (const QJsonValue& value : QJsonDocument::fromJson(clientsJson).array()) {
    const QJsonObject client = value.toObject();
    if (!client.value(QLatin1String("mapped")).toBool() ||
        client.value(QLatin1String("pid")).toVariant().toLongLong() == pid ||
        workspaceSelector(client.value(QLatin1String("workspace")).toObject()) != workspace) {
      continue;
    }
    const QString address = client.value(QLatin1String("address")).toString();
    if (validAddress(address)) {
      addresses.append(address);
    }
  }
  return addresses;
}

int HyprlandGameModeCompositor::countOtherWindows(const QByteArray& clientsJson,
                                                  const QString& workspace, qint64 pid) {
  return otherWindowAddresses(clientsJson, workspace, pid).size();
}

GameModeWorkspaceWindows HyprlandGameModeCompositor::workspaceWindows(const QString& workspace,
                                                                      qint64 pid) {
  QByteArray clients;
  if (!HyprlandEval::command({"-j", "clients"}, &clients)) {
    return {};
  }
  return parseWorkspaceWindows(clients, workspace, pid);
}

GameModeWorkspaceWindows HyprlandGameModeCompositor::parseWorkspaceWindows(
    const QByteArray& clientsJson, const QString& workspace, qint64 pid) {
  const QStringList addresses = otherWindowAddresses(clientsJson, workspace, pid);
  GameModeWorkspaceWindows result{int(addresses.size()), int(addresses.size())};
  for (const QJsonValue& value : QJsonDocument::fromJson(clientsJson).array()) {
    const QJsonObject client = value.toObject();
    if (addresses.contains(client.value(QLatin1String("address")).toString()) &&
        client.value(QLatin1String("class")).toString().compare(
            QLatin1String("steam"), Qt::CaseInsensitive) == 0)
      --result.possibleGames;
  }
  return result;
}

GameModeWindow HyprlandGameModeCompositor::placeholderForPid(qint64 pid) {
  QByteArray clients;
  if (!HyprlandEval::command({"-j", "clients"}, &clients)) {
    return {};
  }
  return parseWindow(clients, {}, pid, true);
}

bool HyprlandGameModeCompositor::holdPlaceholder(QString* error) {
  return eval(holdScript(), error);
}

bool HyprlandGameModeCompositor::prepareOpen(const QString& workspace, const QString& output,
                                             QString* error) {
  return (workspace.isEmpty() || !output.isEmpty()) && eval(openScript(workspace, output), error);
}

bool HyprlandGameModeCompositor::placeWindow(const QString& address, const QString& workspace,
                                             const QString& output, const QString& placeholder,
                                             QString* error) {
  return validAddress(address) && !workspace.isEmpty() && !output.isEmpty() &&
         (placeholder.isEmpty() || validAddress(placeholder)) &&
         eval(placeScript(address, workspace, output, placeholder), error);
}

bool HyprlandGameModeCompositor::returnWindow(const QString& address, const QString& workspace,
                                              const QString& placeholder, QString* error) {
  if (!validAddress(address) || workspace.isEmpty()) {
    return false;
  }
  if (placeholder.isEmpty()) {
    return eval(returnScript(address, workspace), error);
  }
  return validAddress(placeholder) && eval(tradeScript(address, placeholder), error);
}

bool HyprlandGameModeCompositor::focusWindow(const QString& address, QString* error) {
  return validAddress(address) && eval(QStringLiteral("hl.dispatch(hl.dsp.focus({ window = %1 }))")
                                           .arg(luaString(QStringLiteral("address:") + address)),
                                       error);
}

bool HyprlandGameModeCompositor::setWindowMode(const QString& address, int mode, int clientMode,
                                               QString* error) {
  if (!validAddress(address) || mode < 0 || mode > 3 || clientMode < 0 || clientMode > 3)
    return false;
  return eval(QStringLiteral("hl.dispatch(hl.dsp.window.fullscreen_state({ window = %1, internal = "
                             "%2, client = %3 }))")
                  .arg(luaString(QStringLiteral("address:") + address))
                  .arg(mode)
                  .arg(clientMode),
              error);
}

QString HyprlandGameModeCompositor::focusGameScript(const GameModeGameWindow& game,
                                                    const QString& ownerAddress) {
  if (!validAddress(game.address) || (!ownerAddress.isEmpty() && !validAddress(ownerAddress)) ||
      game.address == ownerAddress || game.fullscreen < 0 || game.fullscreen > 3 ||
      game.fullscreenClient < 0 || game.fullscreenClient > 3)
    return {};
  QString script;
  if (!ownerAddress.isEmpty())
    script =
        QStringLiteral(
            "hl.dispatch(hl.dsp.window.fullscreen_state({ window = %1, internal = 0, client = 0 "
            "}))\n")
            .arg(luaString(QStringLiteral("address:") + ownerAddress));
  // Qt remapping/fullscreen can replace a game's compositor fullscreen on this workspace.
  // Restore the modes captured at park, including windowed (0), in the same eval as focus.
  script += QStringLiteral(
                "hl.dispatch(hl.dsp.window.fullscreen_state({ window = %1, internal = %2, client = "
                "%3 }))\n"
                "hl.dispatch(hl.dsp.focus({ window = %1 }))")
                .arg(luaString(QStringLiteral("address:") + game.address))
                .arg(game.fullscreen)
                .arg(game.fullscreenClient);
  return script;
}

bool HyprlandGameModeCompositor::focusGameWindow(const GameModeGameWindow& game, qint64 ownerPid,
                                                 QString* error) {
  if (ownerPid < 0 || game.process.pid == ownerPid || !processAlive(game.process)) {
    setError(error, QStringLiteral("The retained game's identity is no longer valid."));
    return false;
  }
  const auto owner = ownerPid > 0 ? windowForPid(ownerPid) : GameModeWindow{};
  const auto script = focusGameScript(game, owner.address);
  if (script.isEmpty()) {
    setError(error, QStringLiteral("The retained game's presentation is invalid."));
    return false;
  }
  return eval(script, error);
}

bool HyprlandGameModeCompositor::focusWorkspace(const QString& workspace, QString* error) {
  return !workspace.isEmpty() &&
         eval(QStringLiteral("hl.dispatch(hl.dsp.focus({ workspace = %1 }))")
                  .arg(luaString(workspace)),
              error);
}

bool HyprlandGameModeCompositor::focusOutput(const QString& name, QString* error) {
  return !name.isEmpty() &&
         eval(QStringLiteral("hl.dispatch(hl.dsp.focus({ monitor = %1 }))").arg(luaString(name)),
              error);
}

QString HyprlandGameModeCompositor::launchHoldWorkspace() {
  return QStringLiteral("special:omakade-launch");
}

QString HyprlandGameModeCompositor::launchHoldScript(const QString& workspace) {
  // Only windows opening on the session's workspace are held, never Omakade's own, so
  // windows on other displays and workspaces open as usual.
  // The silent workspace already preserves focus. no_initial_focus would also discard
  // a game's initial fullscreen request, so explicitly clear it when replacing old rules.
  // The workspace guard blocks later activation requests, such as Rockstar's sign-in.
  const QString match =
      QStringLiteral("match = { class = %1, workspace = %2 }")
          .arg(luaString(QStringLiteral("negative:^(io\\.github\\.tsouth89\\.Omakade)$")),
               luaString(workspace.isEmpty() ? QStringLiteral("name:omakade") : workspace));
  return heldFocusScript() + QStringLiteral("hl.window_rule({ name = \"omakade-launch-route\", enabled = %1, %2, "
                        "workspace = %3, no_initial_focus = false })")
      .arg(workspace.isEmpty() ? QStringLiteral("false") : QStringLiteral("true"), match,
           luaString(launchHoldWorkspace() + QStringLiteral(" silent")));
}

QString HyprlandGameModeCompositor::steamHoldScript(const QString& workspace) {
  // Steam's client, its updater and its sign-in all carry the class "steam".
  const QString match =
      QStringLiteral("match = { class = %1, workspace = %2 }")
          .arg(luaString(QStringLiteral("^([Ss]team)$")),
               luaString(workspace.isEmpty() ? QStringLiteral("name:omakade") : workspace));
  return heldFocusScript() + QStringLiteral("hl.window_rule({ name = \"omakade-steam-route\", enabled = %1, %2, "
                        "workspace = %3, no_initial_focus = false })")
      .arg(workspace.isEmpty() ? QStringLiteral("false") : QStringLiteral("true"), match,
           luaString(launchHoldWorkspace() + QStringLiteral(" silent")));
}

namespace {
// Mapped windows from `hyprctl -j clients`, on `workspace` only when one is given.
QVector<GameModeHeldWindow> parseClients(const QByteArray& clientsJson, const QString& workspace) {
  using Compositor = HyprlandGameModeCompositor;
  QVector<GameModeHeldWindow> windows;
  for (const QJsonValue& value : QJsonDocument::fromJson(clientsJson).array()) {
    const QJsonObject client = value.toObject();
    const QString address = client.value(QLatin1String("address")).toString();
    if (!client.value(QLatin1String("mapped")).toBool() || !Compositor::validAddress(address) ||
        (!workspace.isEmpty() &&
         Compositor::workspaceSelector(client.value(QLatin1String("workspace")).toObject()) !=
             workspace)) {
      continue;
    }
    const QJsonArray size = client.value(QLatin1String("size")).toArray();
    windows.append({address, client.value(QLatin1String("pid")).toVariant().toLongLong(),
                    client.value(QLatin1String("class")).toString(),
                    client.value(QLatin1String("title")).toString(), size.at(0).toInt(),
                    size.at(1).toInt(),
                    Compositor::workspaceSelector(client.value(QLatin1String("workspace")).toObject())});
  }
  return windows;
}
} // namespace

QVector<GameModeHeldWindow> HyprlandGameModeCompositor::parseHeldWindows(
    const QByteArray& clientsJson) {
  return parseClients(clientsJson, launchHoldWorkspace());
}

QVector<GameModeHeldWindow> HyprlandGameModeCompositor::parseOpenWindows(
    const QByteArray& clientsJson) {
  return parseClients(clientsJson, {});
}

QString HyprlandGameModeCompositor::presentScript(const QString& address, const QString& workspace,
                                                  int width, int height) {
  if (!validAddress(address) || workspace.isEmpty() || width <= 0 || height <= 0) return {};
  const QString window = luaString(QStringLiteral("address:") + address);
  return QStringLiteral(
             "hl.dispatch(hl.dsp.window.move({ window = %1, workspace = %2, follow = false }))\n"
             "hl.dispatch(hl.dsp.window.float({ action = \"on\", window = %1 }))\n"
             "hl.dispatch(hl.dsp.window.resize({ window = %1, x = %3, y = %4, relative = false }))\n"
             "hl.dispatch(hl.dsp.window.center({ window = %1 }))\n"
             "hl.dispatch(hl.dsp.focus({ window = %1 }))")
      .arg(window, luaString(workspace))
      .arg(width)
      .arg(height);
}

QString HyprlandGameModeCompositor::followMouseScript(const QString& address, bool follow) {
  if (!validAddress(address)) return {};
  return QStringLiteral("hl.dispatch(hl.dsp.window.set_prop({ prop = \"no_follow_mouse\", value = %1, "
                        "window = %2 }))")
      .arg(luaString(follow ? QStringLiteral("0") : QStringLiteral("1")),
           luaString(QStringLiteral("address:") + address));
}

bool HyprlandGameModeCompositor::setLaunchHold(const QString& workspace, QString* error) {
  return eval(launchHoldScript(workspace), error);
}

bool HyprlandGameModeCompositor::setSteamHold(const QString& workspace, QString* error) {
  return eval(steamHoldScript(workspace), error);
}

bool HyprlandGameModeCompositor::heldWindows(QVector<GameModeHeldWindow>* windows,
                                             QString* error) {
  QByteArray json;
  if (!windows || !HyprlandEval::command({"-j", "clients"}, &json)) {
    setError(error, QStringLiteral("hyprctl did not answer"));
    return false;
  }
  *windows = parseHeldWindows(json);
  return true;
}

bool HyprlandGameModeCompositor::openWindows(QVector<GameModeHeldWindow>* windows,
                                             QString* error) {
  QByteArray json;
  if (!windows || !HyprlandEval::command({"-j", "clients"}, &json)) {
    setError(error, QStringLiteral("hyprctl did not answer"));
    return false;
  }
  *windows = parseOpenWindows(json);
  return true;
}

bool HyprlandGameModeCompositor::releaseWindow(const QString& address, const QString& workspace,
                                               QString* error) {
  return validAddress(address) && !workspace.isEmpty() &&
         eval(returnScript(address, workspace), error);
}

QString HyprlandGameModeCompositor::holdWindowScript(const QString& address) {
  // The focus guard comes along, as no hold may have been set yet, such as while Steam
  // restarts with no game starting.
  return heldFocusScript() + returnScript(address, launchHoldWorkspace());
}

bool HyprlandGameModeCompositor::holdWindow(const QString& address, QString* error) {
  return validAddress(address) && eval(holdWindowScript(address), error);
}

bool HyprlandGameModeCompositor::presentWindow(const QString& address, const QString& workspace,
                                               int width, int height, QString* error) {
  const QString script = presentScript(address, workspace, width, height);
  return !script.isEmpty() && eval(script, error);
}

bool HyprlandGameModeCompositor::setFollowMouse(const QString& address, bool follow,
                                                QString* error) {
  const QString script = followMouseScript(address, follow);
  return !script.isEmpty() && eval(script, error);
}

bool PactlGameModeAudio::available() {
  return run(QStringLiteral("pactl"), {QStringLiteral("get-default-sink")});
}

QVector<GameModeSink> PactlGameModeAudio::parseSinks(const QByteArray& json, QString* error) {
  QVector<GameModeSink> sinks;
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
    setError(error, parseError.errorString());
    return sinks;
  }
  for (const QJsonValue& value : document.array()) {
    const QJsonObject object = value.toObject();
    GameModeSink sink;
    sink.name = object.value(QLatin1String("name")).toString();
    if (sink.name.isEmpty()) {
      continue;
    }
    sink.description = object.value(QLatin1String("description")).toString();
    sinks.append(sink);
  }
  return sinks;
}

QVector<GameModeSink> PactlGameModeAudio::sinks(QString* error) {
  QByteArray json;
  if (!run(QStringLiteral("pactl"),
           {QStringLiteral("-f"), QStringLiteral("json"), QStringLiteral("list"),
            QStringLiteral("sinks")},
           &json)) {
    setError(error, QStringLiteral("pactl did not answer"));
    return {};
  }
  return parseSinks(json, error);
}

QString PactlGameModeAudio::defaultSink() {
  QString sink;
  (void)readDefaultSink(&sink);
  return sink;
}

bool PactlGameModeAudio::readDefaultSink(QString* sink) {
  QByteArray output;
  if (!run(QStringLiteral("pactl"), {QStringLiteral("get-default-sink")}, &output)) return false;
  *sink = QString::fromUtf8(output).trimmed();
  return true;
}

bool readGameModeDefaultSink(GameModeAudio* audio, QString* sink) {
  if (auto* pactl = dynamic_cast<PactlGameModeAudio*>(audio)) return pactl->readDefaultSink(sink);
  if (!audio || !audio->available()) return false;
  *sink = audio->defaultSink();
  return true;
}

bool PactlGameModeAudio::setDefaultSink(const QString& name, QString* error) {
  if (name.isEmpty() || name.startsWith(QLatin1Char('-'))) {
    return false;
  }
  if (run(QStringLiteral("pactl"), {QStringLiteral("set-default-sink"), name})) {
    return true;
  }
  setError(error, QStringLiteral("pactl could not select %1").arg(name));
  return false;
}

bool OmarchyGameModeNotifications::available() {
  return !QStandardPaths::findExecutable(QStringLiteral("omarchy-shell")).isEmpty();
}

bool OmarchyGameModeNotifications::silenced(bool* silenced) {
  QByteArray output;
  // isDnd is in every Omarchy 4 shell; dndState left in 4.5.
  if (!run(QStringLiteral("omarchy-shell"),
           {QStringLiteral("notifications"), QStringLiteral("isDnd")}, &output)) {
    return false;
  }
  const QByteArray state = output.trimmed();
  if (state != "on" && state != "off") {
    return false;
  }
  if (silenced != nullptr) {
    *silenced = state == "on";
  }
  return true;
}

bool OmarchyGameModeNotifications::setSilenced(bool silenced) {
  if (!run(QStringLiteral("omarchy-shell"),
           {QStringLiteral("notifications"), QStringLiteral("setDnd"),
            silenced ? QStringLiteral("true") : QStringLiteral("false")})) {
    return false;
  }
  // The bar's indicator reads the state on request, the same way Omarchy's own toggle
  // refreshes it.
  run(QStringLiteral("omarchy-shell"),
      {QStringLiteral("-q"), QStringLiteral("omarchy.indicators"), QStringLiteral("refresh")});
  return true;
}

// Retained-session queries distinguish a failed scan from an empty workspace.
bool HyprlandGameModeCompositor::gameWindows(const QString& workspace, qint64 owner,
                                             QVector<GameModeGameWindow>* windows, QString* error) {
  QByteArray json;
  if (!windows || !HyprlandEval::command({"-j", "clients"}, &json)) {
    setError(error, QStringLiteral("Hyprland could not inspect game windows."));
    return false;
  }
  const auto document = QJsonDocument::fromJson(json);
  if (!document.isArray()) {
    setError(error, QStringLiteral("Hyprland returned invalid game windows."));
    return false;
  }
  const auto processes = ProcFs::listProcesses(true);
  windows->clear();
  for (const auto& value : document.array()) {
    const auto client = value.toObject();
    const qint64 pid = client.value("pid").toVariant().toLongLong();
    if (pid == owner || !client.value("mapped").toBool() ||
        workspaceSelector(client.value("workspace").toObject()) != workspace)
      continue;
    const QString address = client.value("address").toString();
    if (!validAddress(address)) {
      setError(error, QStringLiteral("A game window has no usable address."));
      return false;
    }
    bool found = false;
    for (const auto& process : processes) {
      if (process.pid != pid)
        continue;
      found = true;
      // These are excluded as witnesses, never expanded into their descendants.
      if (ProcFs::isLauncherProcess(process))
        break;
      const GameModeProcess identity{pid, process.procStart, process.steamAppId, process.winePrefix,
                                     process.flatpakAppId};
      if (!identity.valid() || !ProcFs::processAlive(pid, process.procStart)) {
        setError(error, QStringLiteral("A game process changed during discovery."));
        return false;
      }
      const int fullscreen = client.value("fullscreen").toInt();
      const int fullscreenClient = client.value("fullscreenClient").toInt();
      if (fullscreen < 0 || fullscreen > 3 || fullscreenClient < 0 || fullscreenClient > 3) {
        setError(error, QStringLiteral("A game window has an invalid fullscreen mode."));
        return false;
      }
      windows->append({address, identity, fullscreen, fullscreenClient, ProcFs::isGamescope(process)});
      break;
    }
    if (!found) {
      setError(error, QStringLiteral("A mapped game's process identity could not be read."));
      return false;
    }
  }
  return true;
}

bool HyprlandGameModeCompositor::processAlive(const GameModeProcess& process) {
  return process.valid() && ProcFs::processAlive(process.pid, process.procStart);
}

bool HyprlandGameModeCompositor::desktopFocus(GameModeDesktopFocus* focus, QString* error) {
  const auto monitors = outputs(error);
  return desktopFocus(monitors, focus, error);
}

bool HyprlandGameModeCompositor::desktopFocus(const QVector<GameModeOutput>& monitors,
                                              GameModeDesktopFocus* focus, QString* error) {
  QByteArray active;
  if (!focus || monitors.isEmpty() || !HyprlandEval::command({"-j", "activewindow"}, &active)) {
    setError(error, QStringLiteral("Hyprland could not capture desktop focus."));
    return false;
  }
  const auto document = QJsonDocument::fromJson(active);
  if (!document.isObject()) {
    setError(error, QStringLiteral("Hyprland returned invalid desktop focus."));
    return false;
  }
  *focus = {};
  for (const auto& monitor : monitors) {
    if (monitor.focused && monitor.enabled) {
      focus->output = monitor.name;
      focus->workspace = monitor.workspace;
    }
  }
  const auto window = document.object();
  const QString address = window.value("address").toString();
  if (validAddress(address))
    focus->address = address;
  if (focus->output.isEmpty() || focus->workspace.isEmpty()) {
    setError(error, QStringLiteral("The focused desktop workspace is unknown."));
    return false;
  }
  return true;
}

QString HyprlandGameModeCompositor::moveWorkspaceScript(const QString& workspace,
                                                        const QString& output) {
  // Verified in LuaBindingsDispatchers.cpp: workspace.move takes workspace and monitor.
  // There is no follow parameter. Move a non-visible workspace to avoid following it.
  return QStringLiteral("hl.dispatch(hl.dsp.workspace.move({ workspace = %1, monitor = %2 }))")
      .arg(luaString(workspace), luaString(output));
}

bool HyprlandGameModeCompositor::moveWorkspace(const QString& workspace, const QString& output,
                                               QString* error) {
  GameModeDesktopFocus before;
  if (workspace.isEmpty() || output.isEmpty() || !desktopFocus(&before, error))
    return false;
  QString script = moveWorkspaceScript(workspace, output);
  if (before.workspace != workspace) {
    script += QStringLiteral("\nhl.dispatch(hl.dsp.focus({ monitor = %1 }))")
                  .arg(luaString(before.output));
    script += QStringLiteral("\nhl.dispatch(hl.dsp.focus({ workspace = %1 }))")
                  .arg(luaString(before.workspace));
    if (!before.address.isEmpty())
      script += QStringLiteral("\nhl.dispatch(hl.dsp.focus({ window = %1 }))")
                    .arg(luaString(QStringLiteral("address:") + before.address));
  }
  if (!eval(script, error))
    return false;
  QByteArray json;
  if (!HyprlandEval::command({"-j", "workspaces"}, &json)) {
    setError(error, QStringLiteral("Workspace relocation could not be verified."));
    return false;
  }
  const auto document = QJsonDocument::fromJson(json);
  if (!document.isArray()) {
    setError(error, QStringLiteral("Hyprland returned invalid workspace placement."));
    return false;
  }
  for (const auto& value : document.array()) {
    const auto entry = value.toObject();
    if (workspaceSelector(entry) == workspace && entry.value("monitor").toString() == output)
      return true;
  }
  setError(error, QStringLiteral("The game workspace did not reach the requested display."));
  return false;
}

bool PactlGameModeAudio::parseStreams(const QByteArray& json, QVector<GameModeStream>* streams,
                                      QString* error) {
  const auto document = QJsonDocument::fromJson(json);
  if (!streams || !document.isArray()) {
    setError(error, QStringLiteral("pactl returned invalid sink inputs."));
    return false;
  }
  streams->clear();
  for (const auto& value : document.array()) {
    const auto entry = value.toObject();
    const auto properties = entry.value("properties").toObject();
    bool indexOk = false;
    const qulonglong index = entry.value("index").toVariant().toString().toULongLong(&indexOk);
    if (!indexOk || index > std::numeric_limits<quint32>::max()) {
      setError(error, QStringLiteral("pactl returned an invalid sink input index."));
      return false;
    }
    GameModeStream stream;
    stream.index = static_cast<quint32>(index);
    stream.process.pid = properties.value("application.process.id").toVariant().toLongLong();
    stream.token = properties.value("object.serial").toVariant().toString();
    stream.muted = entry.value("mute").toBool();
    streams->append(stream);
  }
  return true;
}

bool PactlGameModeAudio::streams(QVector<GameModeStream>* streams, QString* error) {
  QByteArray json;
  if (!run(QStringLiteral("pactl"), {"-f", "json", "list", "sink-inputs"}, &json)) {
    setError(error, QStringLiteral("pactl could not inspect game audio streams."));
    return false;
  }
  if (!parseStreams(json, streams, error))
    return false;
  const auto processes = ProcFs::listProcesses(true);
  QHash<qint64, const ProcessSnapshot*> byPid;
  for (const auto& process : processes)
    byPid.insert(process.pid, &process);
  for (auto& stream : *streams) {
    const auto* process = byPid.value(stream.process.pid);
    if (!process || !ProcFs::processAlive(process->pid, process->procStart))
      continue;
    stream.process.procStart = process->procStart;
    stream.process.steamAppId = process->steamAppId;
    stream.process.winePrefix = process->winePrefix;
    stream.process.flatpakAppId = process->flatpakAppId;
    // Its ancestry from the same snapshot, so a parent and its start time belong together.
    for (int depth = 0; depth < 16 && process->parentPid > 1; ++depth) {
      process = byPid.value(process->parentPid);
      if (!process)
        break;
      stream.ancestors.append(GameModeProcess{process->pid, process->procStart, {}, {}, {}});
    }
  }
  return true;
}

bool PactlGameModeAudio::setStreamMuted(const GameModeStream& stream, bool muted, QString* error) {
  QVector<GameModeStream> current;
  if (!stream.process.valid() || stream.token.isEmpty() || !streams(&current, error))
    return false;
  for (const auto& candidate : current) {
    if (!candidate.sameStream(stream))
      continue;
    // Revalidate process start immediately before the indexed write.
    if (!ProcFs::processAlive(stream.process.pid, stream.process.procStart))
      return false;
    if (run(QStringLiteral("pactl"),
            {"set-sink-input-mute", QString::number(stream.index), muted ? "1" : "0"}))
      return true;
    setError(error, QStringLiteral("pactl could not change the game's mute state."));
    return false;
  }
  setError(error, QStringLiteral("The game audio stream changed before muting."));
  return false;
}

namespace {
qint64 procStartForPid(qint64 pid) {
  if (pid <= 0) return -1;
  QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
  if (!stat.open(QIODevice::ReadOnly)) return -1;
  const QByteArray raw = stat.read(4096);
  const qsizetype closeParen = raw.lastIndexOf(')');
  if (closeParen < 0 || closeParen + 2 >= raw.size()) return -1;
  const QList<QByteArray> fields = raw.mid(closeParen + 2).simplified().split(' ');
  if (fields.size() < 20) return -1;
  bool ok = false;
  const qint64 start = fields.at(19).toLongLong(&ok);
  return ok && start >= 0 ? start : -1;
}

bool isOwnedPowerHoldProcess(qint64 pid) {
  const QFileInfo procInfo(QStringLiteral("/proc/%1").arg(pid));
  if (!procInfo.exists() || procInfo.ownerId() != static_cast<uint>(::geteuid())) return false;
  QFile cmd(QStringLiteral("/proc/%1/cmdline").arg(pid));
  if (!cmd.open(QIODevice::ReadOnly)) return false;
  const QByteArray raw = cmd.read(4096);
  return raw.contains("powerprofilesctl") || raw.contains("Omakade Game Mode");
}
} // namespace

bool PowerProfilesGameModePower::available() {
  if (QStandardPaths::findExecutable(QStringLiteral("powerprofilesctl")).isEmpty()) return false;
  QByteArray output;
  if (!run(QStringLiteral("powerprofilesctl"), {QStringLiteral("list")}, &output)) return false;
  return output.contains("performance:");
}

bool PowerProfilesGameModePower::parseOnAcFromSysfs(const QString& powerSupplyDir) {
  QDir dir(powerSupplyDir);
  if (!dir.exists()) return true;
  bool hasBattery = false;
  bool anyMainsOnline = false;
  const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString& entry : entries) {
    QFile typeFile(dir.filePath(entry + QStringLiteral("/type")));
    if (!typeFile.open(QIODevice::ReadOnly)) continue;
    const QByteArray type = typeFile.read(64).trimmed();
    if (type == "Battery") {
      hasBattery = true;
    } else if (type == "Mains" || type == "USB") {
      QFile onlineFile(dir.filePath(entry + QStringLiteral("/online")));
      if (onlineFile.open(QIODevice::ReadOnly) && onlineFile.read(16).trimmed() == "1") {
        anyMainsOnline = true;
      }
    }
  }
  return !hasBattery || anyMainsOnline;
}

bool PowerProfilesGameModePower::onAcPower(bool* onAc, QString* error) {
  if (!onAc) {
    setError(error, QStringLiteral("Invalid AC power query."));
    return false;
  }
  *onAc = parseOnAcFromSysfs(QStringLiteral("/sys/class/power_supply"));
  return true;
}

bool PowerProfilesGameModePower::holdPerformance(GameModePowerHold* hold, QString* error) {
  return holdPerformanceWithHandshake(hold, {}, error);
}

bool PowerProfilesGameModePower::holdPerformanceWithHandshake(
    GameModePowerHold* hold, const std::function<bool(const GameModePowerHold&)>& beforeAcquire,
    QString* error) {
  if (!hold) {
    setError(error, QStringLiteral("Invalid power hold destination."));
    return false;
  }
  *hold = {};
  const QString ctl = QStandardPaths::findExecutable(QStringLiteral("powerprofilesctl"));
  const QString sleepBin = QStandardPaths::findExecutable(QStringLiteral("sleep"));
  if (ctl.isEmpty() || sleepBin.isEmpty()) {
    setError(error, QStringLiteral("powerprofilesctl or sleep is unavailable."));
    return false;
  }
  const QByteArray ctlBytes = QFile::encodeName(ctl);
  const QByteArray sleepBytes = QFile::encodeName(sleepBin);
  int gatePipe[2]{-1, -1};
  if (::pipe2(gatePipe, O_CLOEXEC) != 0) {
    setError(error, QStringLiteral("Could not create power hold handshake pipe."));
    return false;
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(gatePipe[0]);
    ::close(gatePipe[1]);
    setError(error, QStringLiteral("Could not fork power profile hold helper."));
    return false;
  }
  if (pid == 0) {
    // Child waits for parent to persist `(pid, procStart)` in the journal before exec'ing
    // `powerprofilesctl launch`. If parent aborts or crashes, EOF exits cleanly without
    // ever acquiring the profile.
    ::close(gatePipe[1]);
    (void)::setsid();
    const int devNull = ::open("/dev/null", O_RDWR);
    if (devNull >= 0) {
      ::dup2(devNull, STDIN_FILENO);
      ::dup2(devNull, STDOUT_FILENO);
      ::dup2(devNull, STDERR_FILENO);
      if (devNull > STDERR_FILENO) ::close(devNull);
    }
    char token = 0;
    const ssize_t n = ::read(gatePipe[0], &token, 1);
    ::close(gatePipe[0]);
    if (n != 1 || token != 'G') ::_exit(0);
    char* const argv[] = {
        const_cast<char*>(ctlBytes.constData()),
        const_cast<char*>("launch"),
        const_cast<char*>("--profile"),
        const_cast<char*>("performance"),
        const_cast<char*>("--reason"),
        const_cast<char*>("Omakade Game Mode"),
        const_cast<char*>("--appid"),
        const_cast<char*>("omakade"),
        const_cast<char*>(sleepBytes.constData()),
        const_cast<char*>("infinity"),
        nullptr,
    };
    ::execv(ctlBytes.constData(), argv);
    ::_exit(127);
  }

  ::close(gatePipe[0]);
  qint64 start = -1;
  for (int attempt = 0; attempt < 10 && start < 0; ++attempt) {
    start = procStartForPid(pid);
    if (start < 0) QThread::msleep(5);
  }
  if (start < 0 || !ProcFs::processAlive(pid, start)) {
    ::close(gatePipe[1]);
    int status = 0;
    (void)::waitpid(pid, &status, WNOHANG);
    setError(error, QStringLiteral("Power profile hold exited before starting."));
    return false;
  }
  const GameModePowerHold candidate{static_cast<qint64>(pid), start};
  if (beforeAcquire && !beforeAcquire(candidate)) {
    ::close(gatePipe[1]);
    int status = 0;
    (void)::waitpid(pid, &status, 0);
    setError(error, QStringLiteral("Recovery state could not be saved before acquiring hold."));
    return false;
  }
  const char go = 'G';
  const ssize_t wrote = ::write(gatePipe[1], &go, 1);
  ::close(gatePipe[1]);
  if (wrote != 1) {
    (void)::kill(pid, SIGTERM);
    int status = 0;
    (void)::waitpid(pid, &status, 0);
    setError(error, QStringLiteral("Could not release power hold handshake."));
    return false;
  }
  *hold = candidate;
  return true;
}

bool PowerProfilesGameModePower::releaseHold(const GameModePowerHold& hold, QString* error) {
  if (!hold.valid()) return true;
  if (!ProcFs::processAlive(hold.pid, hold.procStart)) {
    // Only reap if this PID still belongs to our hold helper (never reap an unrelated recycled PID).
    if (isOwnedPowerHoldProcess(hold.pid)) {
      int status = 0;
      (void)::waitpid(static_cast<pid_t>(hold.pid), &status, WNOHANG);
    }
    return true;
  }
  if (!isOwnedPowerHoldProcess(hold.pid)) {
    setError(error, QStringLiteral("Recorded power hold process no longer matches."));
    return false;
  }
  // The hold helper called setsid(), so signal its entire process group to avoid orphaning
  // `sleep infinity`, and reap our direct child so no zombie remains.
  const pid_t pid = static_cast<pid_t>(hold.pid);
  if (::kill(-pid, SIGTERM) != 0) (void)::kill(pid, SIGTERM);
  int status = 0;
  for (int i = 0; i < 20; ++i) {
    if (::waitpid(pid, &status, WNOHANG) == pid || !ProcFs::processAlive(hold.pid, hold.procStart)) {
      (void)::waitpid(pid, &status, WNOHANG);
      return true;
    }
    QThread::msleep(25);
  }
  if (ProcFs::processAlive(hold.pid, hold.procStart) && isOwnedPowerHoldProcess(hold.pid)) {
    if (::kill(-pid, SIGKILL) != 0) (void)::kill(pid, SIGKILL);
    (void)::waitpid(pid, &status, 0);
  }
  return true;
}

bool OmarchyGameModeNightLight::available() {
  return !QStandardPaths::findExecutable(QStringLiteral("omarchy-toggle-nightlight")).isEmpty() &&
         !QStandardPaths::findExecutable(QStringLiteral("hyprctl")).isEmpty();
}

GameModeNightLightState OmarchyGameModeNightLight::parseStatus(const QByteArray& json) {
  GameModeNightLightState result;
  const QJsonDocument doc = QJsonDocument::fromJson(json);
  if (!doc.isObject()) return result;
  const QJsonObject obj = doc.object();
  if (!obj.contains(QStringLiteral("enabled"))) return result;
  result.known = true;
  result.enabled = obj.value(QStringLiteral("enabled")).toBool();
  result.temperature = obj.value(QStringLiteral("temperature")).toInt(0);
  return result;
}

GameModeNightLightState OmarchyGameModeNightLight::state(QString* error) {
  QByteArray output;
  if (!run(QStringLiteral("omarchy-toggle-nightlight"), {QStringLiteral("--status")}, &output)) {
    setError(error, QStringLiteral("Could not query night light status."));
    return {};
  }
  const GameModeNightLightState st = parseStatus(output);
  if (!st.known) setError(error, QStringLiteral("Night light status output was invalid."));
  return st;
}

bool OmarchyGameModeNightLight::disable(QString* error) {
  if (!HyprlandEval::command({QStringLiteral("hyprsunset"), QStringLiteral("identity")})) {
    setError(error, QStringLiteral("Could not pause night light through hyprsunset."));
    return false;
  }
  if (!QStandardPaths::findExecutable(QStringLiteral("omarchy-shell")).isEmpty()) {
    run(QStringLiteral("omarchy-shell"),
        {QStringLiteral("-q"), QStringLiteral("nightlight"), QStringLiteral("refresh")});
  }
  return true;
}

bool OmarchyGameModeNightLight::restoreTemperature(int temperature, QString* error) {
  if (temperature < 1000 || temperature > 20000) {
    setError(error, QStringLiteral("Refusing out-of-range night light temperature."));
    return false;
  }
  if (!HyprlandEval::command(
          {QStringLiteral("hyprsunset"), QStringLiteral("temperature"),
           QString::number(temperature)})) {
    setError(error, QStringLiteral("Could not restore night light temperature."));
    return false;
  }
  if (!QStandardPaths::findExecutable(QStringLiteral("omarchy-shell")).isEmpty()) {
    run(QStringLiteral("omarchy-shell"),
        {QStringLiteral("-q"), QStringLiteral("nightlight"), QStringLiteral("refresh")});
  }
  return true;
}

bool HyprlandGameModeEffects::allowedOption(const QString& option) {
  return option == QLatin1String("misc:vrr") ||
         option == QLatin1String("decoration:blur:enabled") ||
         option == QLatin1String("animations:enabled");
}

bool HyprlandGameModeEffects::parseOptionInt(const QByteArray& json, int* value) {
  if (!value) return false;
  const QJsonDocument doc = QJsonDocument::fromJson(json);
  if (!doc.isObject()) return false;
  const QJsonObject obj = doc.object();
  if (!obj.contains(QStringLiteral("int")) || !obj.value(QStringLiteral("int")).isDouble()) {
    return false;
  }
  *value = obj.value(QStringLiteral("int")).toInt();
  return true;
}

bool HyprlandGameModeEffects::available() {
  return !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") &&
         !QStandardPaths::findExecutable(QStringLiteral("hyprctl")).isEmpty();
}

bool HyprlandGameModeEffects::readOption(const QString& option, int* value, QString* error) {
  if (!allowedOption(option) || !value) {
    setError(error, QStringLiteral("Unsupported Hyprland option."));
    return false;
  }
  QByteArray json;
  if (!HyprlandEval::command({QStringLiteral("-j"), QStringLiteral("getoption"), option}, &json)) {
    setError(error, QStringLiteral("Could not read Hyprland option %1.").arg(option));
    return false;
  }
  if (!parseOptionInt(json, value)) {
    setError(error, QStringLiteral("Could not parse Hyprland option %1.").arg(option));
    return false;
  }
  return true;
}

bool HyprlandGameModeEffects::setOption(const QString& option, int value, QString* error) {
  if (!allowedOption(option) || value < 0 || value > 3) {
    setError(error, QStringLiteral("Unsupported Hyprland option or value."));
    return false;
  }
  if (!HyprlandEval::command(
          {QStringLiteral("keyword"), option, QString::number(value)})) {
    setError(error, QStringLiteral("Could not set Hyprland option %1.").arg(option));
    return false;
  }
  return true;
}
