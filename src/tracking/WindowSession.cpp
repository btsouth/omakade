#include "tracking/WindowSession.h"

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>

namespace WindowSession {

namespace {
// Chromium-family browsers name a --app window <browser>-<host>__<path>-<profile>, so Game
// Vibes Studio's window is chrome-127.0.0.1__game-vibes-Default in Chrome or Chromium,
// brave-127.0.0.1__game-vibes-Default in Brave, and so on.
const QRegularExpression& gameVibesClass() {
  static const QRegularExpression pattern(QStringLiteral("^[a-z0-9-]+-127\\.0\\.0\\.1__game-vibes-.+$"));
  return pattern;
}

bool run(const QProcessEnvironment& environment, const QStringList& arguments, QByteArray* output) {
  QProcess process;
  process.setProcessEnvironment(environment);
  process.start(QStringLiteral("hyprctl"), arguments);
  if (!process.waitForStarted(1000)) return false;
  if (!process.waitForFinished(1500)) {
    process.kill();
    process.waitForFinished(500);
    return false;
  }
  if (output) *output = process.readAllStandardOutput();
  return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

QString luaString(const QString& value) {
  QString escaped = value;
  escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""));
  return QLatin1Char('"') + escaped + QLatin1Char('"');
}
} // namespace

bool isWindowSessionSource(const QString& source) {
  return source == QLatin1String("Game Vibes");
}

bool isWindowSession(const QVariantMap& session) {
  return session.value(QStringLiteral("kind")).toString() == QLatin1String(kKind);
}

bool isWindowSession(const QJsonObject& session) {
  return session.value(QStringLiteral("kind")).toString() == QLatin1String(kKind);
}

bool matchesClass(const QString& windowClass, const QString& source) {
  return isWindowSessionSource(source) && gameVibesClass().match(windowClass).hasMatch();
}

bool matches(const QJsonObject& client, const QString& source) {
  if (client.contains(QStringLiteral("mapped")) && !client.value(QStringLiteral("mapped")).toBool())
    return false;
  return matchesClass(client.value(QStringLiteral("class")).toString(), source) ||
         matchesClass(client.value(QStringLiteral("initialClass")).toString(), source);
}

QJsonObject find(const QJsonArray& clients, const QString& source, const QString& preferredAddress) {
  QJsonObject first;
  for (const auto& value : clients) {
    const QJsonObject client = value.toObject();
    if (!matches(client, source) || !validAddress(client.value(QStringLiteral("address")).toString()))
      continue;
    if (!preferredAddress.isEmpty() && client.value(QStringLiteral("address")).toString() == preferredAddress)
      return client;
    if (first.isEmpty()) first = client;
  }
  return first;
}

bool validAddress(const QString& address) {
  static const QRegularExpression pattern(QStringLiteral("^0x[0-9a-fA-F]{1,16}$"));
  return pattern.match(address).hasMatch();
}

QString closeScript(const QString& address) {
  return QStringLiteral("hl.dispatch(hl.dsp.window.close({ window = %1 }))")
      .arg(luaString(QStringLiteral("address:") + address));
}

bool readClients(const QProcessEnvironment& environment, QJsonArray* clients) {
  QByteArray output;
  if (!run(environment, {QStringLiteral("-j"), QStringLiteral("clients")}, &output)) return false;
  const QJsonDocument document = QJsonDocument::fromJson(output);
  if (!document.isArray()) return false;
  if (clients) *clients = document.array();
  return true;
}

CloseResult close(const QString& address, const QString& source, int waitMs,
                  const QProcessEnvironment& environment) {
  if (!validAddress(address) || !isWindowSessionSource(source)) return CloseResult::NotFound;
  const auto present = [&address, &source](const QJsonArray& clients) {
    const QJsonObject client = find(clients, source, address);
    return !client.isEmpty() && client.value(QStringLiteral("address")).toString() == address;
  };
  QJsonArray clients;
  if (!readClients(environment, &clients)) return CloseResult::Failed;
  // Only a window that is still this source's: an address can come back on another window.
  if (!present(clients)) return CloseResult::NotFound;
  QByteArray output;
  if (!run(environment, {QStringLiteral("eval"), closeScript(address)}, &output) || output.trimmed() != "ok")
    return CloseResult::Failed;
  QElapsedTimer clock;
  clock.start();
  for (;;) {
    if (readClients(environment, &clients) && !present(clients)) return CloseResult::Closed;
    if (clock.elapsed() >= waitMs) return CloseResult::StillOpen;
    QThread::msleep(100);
  }
}

} // namespace WindowSession
