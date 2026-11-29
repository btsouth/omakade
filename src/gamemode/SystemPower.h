#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

// Sleep and power off, for Game Mode: it is fullscreen with no bar and often no keyboard,
// so the pad is the only way to put the machine away.
class SystemPower final : public QObject {
  Q_OBJECT
  // False where nothing can be run, as in tests. The controls are not offered then.
  Q_PROPERTY(bool available READ available CONSTANT)

public:
  // Starts `program` with `arguments` and returns whether it started.
  using Runner = std::function<bool(const QString& program, const QStringList& arguments)>;
  // Finds a program on PATH, empty when there is none.
  using Finder = std::function<QString(const QString& program)>;

  explicit SystemPower(Runner runner, Finder finder = {}, QObject* parent = nullptr);

  // Runs commands for real, detached from Omakade.
  static Runner detachedRunner();

  [[nodiscard]] bool available() const { return static_cast<bool>(m_runner); }
  Q_INVOKABLE bool suspend();
  // Omarchy's own shutdown closes windows first, so games get to save; plain systemd otherwise.
  Q_INVOKABLE bool powerOff();

private:
  Runner m_runner;
  Finder m_finder;
};
