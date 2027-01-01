#include "guidebutton/SteamController.h"

#include <QDir>
#include <QFile>
#include <QHash>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>

namespace {
// Wired, Bluetooth, the wireless puck and the Steam Machine's built-in receiver.
constexpr std::array<quint32, 4> kProducts{0x1302, 0x1303, 0x1304, 0x1305};
constexpr quint32 kValve = 0x28de;

// Report numbers and layout as in the kernel's hid-steam.c and SDL's SDL_hidapi_steam_triton.c.
// All three input reports begin with a sequence number and the same 32 button bits.
constexpr quint8 kInput = 0x42;
constexpr quint8 kInputBluetooth = 0x45;
constexpr quint8 kInputTimestamp = 0x47;
constexpr quint8 kWirelessOld = 0x46;
constexpr quint8 kWireless = 0x79;
constexpr int kButtonsEnd = 6;
constexpr quint32 kPadTouch = 1U << 21 | 1U << 25;
// Right stick, right pad, left stick, left pad, right grip and left grip, all touch sensors.
constexpr quint32 kTouch = kPadTouch | 1U << 20 | 1U << 24 | 1U << 28 | 1U << 29;
// The two highest bits have no known meaning.
constexpr quint32 kUnknown = 3U << 30;

QByteArray processName(const QByteArray& pid) {
  QFile comm(QStringLiteral("/proc/%1/comm").arg(QString::fromLatin1(pid)));
  return comm.open(QIODevice::ReadOnly) ? comm.readAll() : QByteArray();
}

bool sameDevice(const struct stat& a, const struct stat& b) {
  // A sandboxed Steam can have its own /dev, where only the device number is the same.
  return S_ISCHR(a.st_mode) ? S_ISCHR(b.st_mode) && a.st_rdev == b.st_rdev
                            : a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
} // namespace

QList<SteamController::Node> SteamController::scan(const QString& devDir, const QString& sysDir) {
  QList<Node> found;
  const QStringList nodes = QDir(devDir).entryList({QStringLiteral("hidraw*")}, QDir::System);
  for (const QString& node : nodes) {
    QFile uevent(sysDir + QLatin1Char('/') + node + QStringLiteral("/device/uevent"));
    if (!uevent.open(QIODevice::ReadOnly)) {
      continue;
    }
    bool matches = false;
    QString name;
    for (const QByteArray& line : uevent.readAll().split('\n')) {
      if (line.startsWith("HID_ID=")) {
        // Bus, vendor and product: 0003:000028DE:00001304.
        const QList<QByteArray> id = line.mid(7).trimmed().split(':');
        const quint32 product = id.value(2).toUInt(nullptr, 16);
        matches = id.value(1).toUInt(nullptr, 16) == kValve &&
                  std::find(kProducts.begin(), kProducts.end(), product) != kProducts.end();
      } else if (line.startsWith("HID_NAME=")) {
        name = QString::fromUtf8(line.mid(9)).trimmed();
      }
    }
    if (matches) {
      found.append(Node{.node = node, .name = name});
    }
  }
  return found;
}

QSet<QString> SteamController::openElsewhere(const QString& devDir, const QSet<QString>& nodes) {
  QHash<QByteArray, struct stat> wanted;
  for (const QString& node : nodes) {
    struct stat device {};
    if (::stat(QFile::encodeName(devDir + QLatin1Char('/') + node).constData(), &device) == 0) {
      wanted.insert(QFile::encodeName(node), device);
    }
  }
  QSet<QString> open;
  DIR* processes = wanted.isEmpty() ? nullptr : ::opendir("/proc");
  if (processes == nullptr) {
    return open;
  }
  const QByteArray self = processName("self");
  while (const dirent* process = ::readdir(processes)) {
    if (process->d_name[0] < '0' || process->d_name[0] > '9') {
      continue;
    }
    // Another user's processes cannot be read here, and cannot be this user's Steam.
    const QByteArray directory = QByteArray("/proc/") + process->d_name + "/fd/";
    DIR* files = ::opendir(directory.constData());
    if (files == nullptr) {
      continue;
    }
    const bool copy = processName(process->d_name) == self;
    while (const dirent* file = copy ? nullptr : ::readdir(files)) {
      // The link's text settles nearly every descriptor without touching the file behind it,
      // which could be on a filesystem that is slow to answer.
      std::array<char, 512> target{};
      const QByteArray link = directory + file->d_name;
      const ssize_t length = ::readlink(link.constData(), target.data(), target.size());
      if (length <= 0) {
        continue;
      }
      const QByteArray path(target.data(), length);
      const QByteArray name = path.mid(path.lastIndexOf('/') + 1);
      const auto node = wanted.constFind(name);
      struct stat device {};
      if (node != wanted.cend() && ::stat(link.constData(), &device) == 0 &&
          sameDevice(*node, device)) {
        open.insert(QFile::decodeName(name));
      }
    }
    ::closedir(files);
    if (open.size() == wanted.size()) {
      break;
    }
  }
  ::closedir(processes);
  return open;
}

SteamController::Report SteamController::parse(const QByteArray& report) {
  if (report.isEmpty()) {
    return {};
  }
  const auto byte = [&report](int index) { return quint32(quint8(report.at(index))); };
  switch (quint8(report.at(0))) {
  case kWirelessOld:
  case kWireless:
    return {.kind = Report::Kind::Connection};
  case kInput:
  case kInputBluetooth:
  case kInputTimestamp: {
    if (report.size() < kButtonsEnd) {
      return {};
    }
    const quint32 bits = byte(2) | byte(3) << 8 | byte(4) << 16 | byte(5) << 24;
    return {.kind = Report::Kind::Buttons,
            .buttons = bits & ~(kTouch | kUnknown),
            .padTouches = bits & kPadTouch};
  }
  default:
    return {};
  }
}
