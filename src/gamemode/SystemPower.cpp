#include "gamemode/SystemPower.h"

#include <QProcess>
#include <QStandardPaths>

SystemPower::SystemPower(Runner runner, Finder finder, QObject* parent)
    : QObject(parent), m_runner(std::move(runner)),
      m_finder(finder ? std::move(finder) : Finder([](const QString& program) {
        return QStandardPaths::findExecutable(program);
      })) {}

SystemPower::Runner SystemPower::detachedRunner() {
  return [](const QString& program, const QStringList& arguments) {
    return QProcess::startDetached(program, arguments);
  };
}

bool SystemPower::suspend() {
  return m_runner && m_runner(QStringLiteral("systemctl"), {QStringLiteral("suspend")});
}

bool SystemPower::powerOff() {
  if (!m_runner) return false;
  const QString omarchy = m_finder(QStringLiteral("omarchy-cmd-shutdown"));
  if (!omarchy.isEmpty()) return m_runner(omarchy, {});
  return m_runner(QStringLiteral("systemctl"), {QStringLiteral("poweroff")});
}
