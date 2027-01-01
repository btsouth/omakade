#pragma once

#include "guidebutton/GuidePress.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <sys/types.h>

class QSocketNotifier;

// Watches every controller's Guide or Home button through evdev and reports presses. It only
// reads: no device is grabbed, written to, remapped or created, so games, Steam Input and
// other readers see exactly what they did before. Only devices sysfs describes as controllers
// are opened, and each reader asks the kernel for button and d-pad events alone, so stick and
// trigger motion never wakes this process.
//
// The Steam Controller (2026) has no such device while Steam is using it, so its Steam button is
// read from the controller's own reports instead: see watchSteamControllers().
class GuideListener final : public QObject {
  Q_OBJECT

public:
  struct Controller {
    QString node;
    // The input device behind the node, which a later controller reusing the node name does
    // not share.
    QString id;
    QString name;
    // Made by software, such as Steam Input's pad, rather than a driver for hardware.
    bool virtualDevice = false;
    QString driver;
    quint16 vendor = 0;
    quint16 product = 0;
    bool compactHidButtons = false;
    // Its own capture button, which saves a highlight clip. Empty for most controllers.
    QList<int> captureButtons;
  };

  explicit GuideListener(QString devDir = QStringLiteral("/dev/input"),
                         QString sysDir = QStringLiteral("/sys/class/input"),
                         QObject* parent = nullptr);
  ~GuideListener() override;

  // Also reads the Steam Controller's hidraw nodes, each only for as long as another program,
  // which is to say Steam, has it open. Call before start().
  void watchSteamControllers(const QString& devDir = QStringLiteral("/dev"),
                             const QString& sysDir = QStringLiteral("/sys/class/hidraw"));
  void start();
  // The controllers sysfs lists now, opened or not.
  [[nodiscard]] static QList<Controller> scan(const QString& devDir, const QString& sysDir);
  [[nodiscard]] QStringList openNodes() const;

signals:
  void preparing(const QString& node, const QString& name);
  void pressed(const QString& node, const QString& name);
  // The button stayed down alone for GuidePress::kHoldMs; its release is not a press.
  void held(const QString& node, const QString& name);
  // The controller's capture button went down.
  void capture(const QString& node, const QString& name);
  void devicesChanged();

private:
  struct Device {
    int fd = -1;
    dev_t rdev = 0;
    ino_t inode = 0;
    QString name;
    QSocketNotifier* notifier = nullptr;
    bool dropping = false;
    // The kernel stamps events on the monotonic clock; otherwise read time stands in.
    bool eventTimes = false;
    QList<int> triggers;
    bool watchingTriggers = false;
  };

  struct SteamDevice {
    int fd = -1;
    QString name;
    QSocketNotifier* notifier = nullptr;
    quint32 buttons = 0;
    bool padTouched = false;
  };

  void rescan();
  // Zero once the controller is open, otherwise the errno that refused it.
  int open(const Controller& controller);
  void close(const QString& node);
  void read(const QString& node);
  void watchTriggers(const QString& node, Device& device, qint64 now);
  // The Guide button went down: say so, and report a hold if it stays down alone.
  void guideDown(const QString& node, const QString& name);
  void readSteamWatch();
  void rescanSteam();
  bool openSteam(const QString& node, const QString& name);
  void closeSteam(const QString& node);
  void readSteam(const QString& node);
  // Takes one report; true when it completes a press.
  bool steamReport(const QString& node, SteamDevice& device, const QByteArray& report, qint64 now);
  [[nodiscard]] bool current(const QString& node, const Device& device) const;

  QString m_devDir;
  QString m_sysDir;
  QHash<QString, Device> m_devices;
  // Controllers that could not be opened yet, by device, with the attempts left. udev grants
  // access a moment after a node appears, so a refusal right after a hotplug is retried briefly.
  QHash<QString, int> m_waiting;
  QSet<QString> m_reported;
  QFileSystemWatcher m_watcher;
  QTimer m_retry;
  QString m_hidDevDir;
  QString m_hidSysDir;
  QHash<QString, SteamDevice> m_steam;
  // inotify tells when nodes come and go and when a program opens or closes one, so nothing here
  // polls. Watches on the nodes, by node name.
  int m_steamWatch = -1;
  QHash<QString, int> m_steamWatches;
  QTimer m_steamRescan;
  GuidePress m_press;
};
