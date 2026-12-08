#pragma once
#include <QJsonArray>
#include <QProcessEnvironment>
#include <QJsonObject>
#include <QVariantMap>
#include <QString>
#include <vector>

namespace GuideActions {
QVariantMap performanceSource(qint64 pid, qint64 start);
QJsonObject performance(const QVariantMap& source);
// MangoHud loads hidden for the guide's stats; `visible` shows its overlay as well.
QString mangoConfig(const QString& socket, const QString& level, int limit, bool visible = false);
QProcessEnvironment mangoEnvironment(QProcessEnvironment base, bool installed,
                                     const QString& config, bool visible = false);
// Pins an exact process tree for graceful termination and later explicit escalation.
class Tree final {
public:
  ~Tree();
  bool pin(qint64 pid, qint64 start);
  bool adopt(const QJsonArray& identities);
  QJsonArray identities() const;
  void signal(int number, qint64 exceptPid = -1);
  // Asks the game to stop. Gamescope ignores this and a game whose Gamescope goes first can
  // abort, but Gamescope closes by itself once its game has, so it is left out while the
  // tree holds anything else.
  void signalGame(int number, qint64 exceptPid = -1);
  bool alive() const;
  void clear();
private:
  struct Entry { qint64 pid, start; int fd; };
  std::vector<Entry> m_entries;
};
}
