#include "tracking/HyprlandEval.h"

#include <QDeadlineTimer>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <sys/stat.h>
#include <utility>

namespace HyprlandEval {
namespace {
constexpr int kCommandTimeoutMs = 2500;

QString socketPath(const QString& name, const QString& executable) {
  const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
  const QString instance = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
  if (runtime.isEmpty() || instance.isEmpty()) return {};

  // A PATH override (including the test shims) owns the command even if a real
  // compositor is running. With no hyprctl installed the socket still works.
  if (!executable.isEmpty() &&
      QFileInfo(executable).canonicalFilePath() != QStringLiteral("/usr/bin/hyprctl"))
    return {};

  const QString path = runtime + QStringLiteral("/hypr/") + instance + u'/' + name;
  struct stat info {};
  return ::stat(QFile::encodeName(path).constData(), &info) == 0 && S_ISSOCK(info.st_mode)
             ? path : QString{};
}

bool runExecutable(const QString& executable, const QStringList& arguments, QByteArray* output) {
  if (executable.isEmpty()) {
    return false;
  }
  QProcess process;
  process.start(executable, arguments);
  if (!process.waitForStarted(kCommandTimeoutMs)) {
    return false;
  }
  if (!process.waitForFinished(kCommandTimeoutMs)) {
    process.kill();
    process.waitForFinished(kCommandTimeoutMs);
    return false;
  }
  if (output != nullptr) {
    *output = process.readAllStandardOutput();
  }
  return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

} // namespace

bool run(const QString& program, const QStringList& arguments, QByteArray* output) {
  return runExecutable(QStandardPaths::findExecutable(program), arguments, output);
}

bool command(const QStringList& arguments, QByteArray* output) {
  const QString executable = QStandardPaths::findExecutable(QStringLiteral("hyprctl"));
  const QString path = socketPath(QStringLiteral(".socket.sock"), executable);
  QLocalSocket socket;
  if (!path.isEmpty()) {
    socket.connectToServer(path);
    if (socket.state() == QLocalSocket::ConnectedState || socket.waitForConnected(100)) {
      QStringList words = arguments;
      const QByteArray flags = words.removeAll(QStringLiteral("-j")) ? "j/" : "/";
      const QByteArray request = flags + words.join(u' ').toUtf8();
      const QDeadlineTimer deadline(kCommandTimeoutMs);
      if (socket.write(request) != request.size()) return false;
      while (socket.bytesToWrite() > 0 && !deadline.hasExpired())
        if (!socket.waitForBytesWritten(static_cast<int>(deadline.remainingTime()))) return false;
      if (socket.bytesToWrite() != 0) return false;

      QByteArray reply;
      while (true) {
        reply += socket.readAll();
        if (socket.state() == QLocalSocket::UnconnectedState) break;
        if (deadline.hasExpired()) return false;
        if (!socket.waitForReadyRead(static_cast<int>(deadline.remainingTime())) &&
            socket.state() != QLocalSocket::UnconnectedState)
          return false;
      }
      if (socket.error() != QLocalSocket::PeerClosedError || reply.isEmpty()) return false;
      if (output) *output = std::move(reply);
      // Once connected, never replay a command that may already have taken effect.
      return true;
    }
  }
  return runExecutable(executable, arguments, output);
}

QString eventSocketPath() {
  return socketPath(QStringLiteral(".socket2.sock"),
                    QStandardPaths::findExecutable(QStringLiteral("hyprctl")));
}

bool eval(const QString& script, QString* error) {
  QByteArray output;
  const bool ran = command({QStringLiteral("eval"), script}, &output);
  if (ran && output.trimmed() == "ok") {
    return true;
  }
  if (error != nullptr) {
    *error = QString::fromUtf8(output).trimmed();
  }
  return false;
}

bool available() {
  return !qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty() &&
         eval(QStringLiteral("return 1"));
}

QString luaString(const QString& value) {
  QString quoted = QStringLiteral("\"");
  for (const QChar character : value) {
    const char16_t code = character.unicode();
    if (code == u'\\' || code == u'"') {
      quoted += QLatin1Char('\\');
      quoted += character;
    } else if (code < 0x20 || code == 0x7f) {
      quoted += QStringLiteral("\\%1").arg(static_cast<int>(code), 3, 10, QLatin1Char('0'));
    } else {
      quoted += character;
    }
  }
  return quoted + QLatin1Char('"');
}

bool validAddress(const QString& address) {
  static const QRegularExpression pattern(QStringLiteral("^0x[0-9a-fA-F]{1,16}$"));
  return pattern.match(address).hasMatch();
}

} // namespace HyprlandEval
