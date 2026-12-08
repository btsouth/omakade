#include "tracking/HyprlandEval.h"

#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace HyprlandEval {
namespace {
constexpr int kCommandTimeoutMs = 2500;
}

bool run(const QString& program, const QStringList& arguments, QByteArray* output) {
  const QString executable = QStandardPaths::findExecutable(program);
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

bool eval(const QString& script, QString* error) {
  QByteArray output;
  const bool ran = run(QStringLiteral("hyprctl"), {QStringLiteral("eval"), script}, &output);
  if (ran && output.trimmed() == "ok") {
    return true;
  }
  if (error != nullptr) {
    *error = QString::fromUtf8(output).trimmed();
  }
  return false;
}

bool available() {
  QByteArray output;
  return !qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty() &&
         run(QStringLiteral("hyprctl"), {QStringLiteral("eval"), QStringLiteral("return 1")},
             &output) &&
         output.trimmed() == "ok";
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
