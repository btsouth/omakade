#pragma once

#include <QByteArray>
#include <QList>
#include <QSet>
#include <QString>

// The Steam Controller (2026) as hidraw shows it. While Steam has one open, the kernel's
// hid-steam driver removes the controller's gamepad device, and the pad Steam Input makes in its
// place never carries the Steam button. The controller's own reports still do, and hidraw gives
// every reader a copy of them, so this is the one place the button can be seen.
namespace SteamController {
struct Node {
  QString node;  // hidraw3
  QString name;
};

// The controller's hidraw nodes, from sysfs. A wireless puck has one for each controller it can
// pair with, connected or not.
[[nodiscard]] QList<Node> scan(const QString& devDir, const QString& sysDir);

// The given nodes that another program has open. Opening a node that nothing else is using would
// itself make the kernel remove its gamepad, so these are the only ones to read. A second copy of
// this program does not count, or the two would keep each other's nodes open after Steam closes.
[[nodiscard]] QSet<QString> openElsewhere(const QString& devDir, const QSet<QString>& nodes);

struct Report {
  enum class Kind {
    Other,
    // A wireless controller connected to or left the puck, whose node stays either way.
    Connection,
    Buttons,
  };
  Kind kind = Kind::Other;
  // Only what is pressed: a thumb resting on a stick, pad or grip is not a button.
  quint32 buttons = 0;
  // The trackpads with a finger on them, a bit for each.
  quint32 padTouches = 0;
};

// Room for the longest report; each read returns one.
constexpr int kReadSize = 512;
constexpr quint32 kSteamButton = 1U << 16;
[[nodiscard]] Report parse(const QByteArray& report);
} // namespace SteamController
