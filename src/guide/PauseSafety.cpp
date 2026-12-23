#include "guide/PauseSafety.h"
#include "tracking/ProcFs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <unistd.h>

namespace PauseSafety {
namespace {

bool contains(const QString& text, std::initializer_list<const char*> words) {
  for (const char* word : words)
    if (text.contains(QLatin1String(word))) return true;
  return false;
}

// Mode names as IGDB, Steam, GOG and Microsoft write them. Anything played with others counts.
bool sharedMode(const QString& name) {
  static const QRegularExpression mmo(QStringLiteral(R"(\bmmo)"), QRegularExpression::CaseInsensitiveOption);
  return mmo.match(name).hasMatch() ||
         contains(name.toLower(), {"multi", "co-op", "coop", "co-operative", "cooperative", "pvp",
                                   "massively", "battle royale", "split screen",
                                   "split-screen", "shared", "remote play together", "crossplay",
                                   "cross-play", "cross-platform", "online", "anti-cheat"});
}

bool soloMode(const QString& name) {
  const QString mode = name.toLower();
  return mode == QLatin1String("single") || mode == QLatin1String("singleplayer") ||
         contains(mode, {"single player", "single-player"});
}

PlayMode fromNames(const QStringList& names) {
  bool solo = false;
  for (const auto& name : names) {
    if (sharedMode(name)) return PlayMode::Multiplayer;
    solo = solo || soloMode(name);
  }
  return solo ? PlayMode::SinglePlayer : PlayMode::Unknown;
}

// procfs prints addresses as native-endian 32-bit words, and Omakade's platforms are all
// little endian, so 127.0.0.1 reads 0100007F.
bool loopback(const QString& address) {
  if (address.size() == 8) return address.endsWith(QLatin1String("7F"));
  return address == QLatin1String("00000000000000000000000001000000") ||
         (address.startsWith(QLatin1String("0000000000000000FFFF0000")) &&
          address.endsWith(QLatin1String("7F")));
}

bool unset(const QString& address) {
  return address.count(QLatin1Char('0')) == address.size();
}

QHash<QByteArray, Socket> socketTable(qint64 pid) {
  QHash<QByteArray, Socket> result;
  for (const char* name : {"tcp", "tcp6", "udp", "udp6"}) {
    QFile file(QStringLiteral("/proc/%1/net/%2").arg(pid).arg(QLatin1String(name)));
    if (!file.open(QIODevice::ReadOnly)) continue;
    const auto lines = file.readAll().split('\n');
    for (qsizetype i = 1; i < lines.size(); ++i) {
      const auto fields = lines.at(i).simplified().split(' ');
      if (fields.size() < 10) continue;
      const auto local = fields.at(1).split(':'), remote = fields.at(2).split(':');
      if (local.size() != 2 || remote.size() != 2) continue;
      result.insert(fields.at(9), {QByteArrayView(name).startsWith("udp"), fields.at(3).toInt(nullptr, 16),
                                   QString::fromLatin1(local.at(0)), QString::fromLatin1(remote.at(0)),
                                   local.at(1).toInt(nullptr, 16), remote.at(1).toInt(nullptr, 16)});
    }
  }
  return result;
}

QString canonicalPrefix(const QString& prefix) {
  const QString path = prefix.isEmpty() ? QDir::homePath() + QStringLiteral("/.wine") : prefix;
  const QString canonical = QFileInfo(path).canonicalFilePath();
  return canonical.isEmpty() ? QDir::cleanPath(path) : canonical;
}

} // namespace

bool isEmulator(const QString& source) {
  // Sources the library names, then the ones only the recorder does, from
  // resources/sessiond-profiles.json.
  static const QSet<QString> emulators{
      QStringLiteral("RetroArch"), QStringLiteral("PCSX2"),   QStringLiteral("RPCS3"),
      QStringLiteral("PPSSPP"),    QStringLiteral("Ryujinx"), QStringLiteral("Cemu"),
      QStringLiteral("melonDS"),   QStringLiteral("Dolphin"), QStringLiteral("shadPS4"),
      QStringLiteral("RomM"),      QStringLiteral("Xenia"),   QStringLiteral("Lichii"),
      QStringLiteral("Kyty"),      QStringLiteral("ScummVM"),
      QStringLiteral("Eden"),      QStringLiteral("mGBA"),    QStringLiteral("SameBoy"),
      QStringLiteral("bsnes"),     QStringLiteral("Snes9x"),  QStringLiteral("Nestopia"),
      QStringLiteral("FCEUX"),     QStringLiteral("Mednafen"), QStringLiteral("Mupen64Plus"),
      QStringLiteral("BlastEm"),   QStringLiteral("Gens"),    QStringLiteral("Flycast"),
      QStringLiteral("DuckStation"), QStringLiteral("Azahar"), QStringLiteral("xemu")};
  return emulators.contains(source);
}

PlayMode combine(PlayMode a, PlayMode b) {
  if (a == PlayMode::Multiplayer || b == PlayMode::Multiplayer) return PlayMode::Multiplayer;
  return a == PlayMode::SinglePlayer || b == PlayMode::SinglePlayer ? PlayMode::SinglePlayer
                                                                    : PlayMode::Unknown;
}

bool pausesByDefault(PlayMode mode, const QString& source) {
  return mode == PlayMode::SinglePlayer ||
         (mode == PlayMode::Unknown && source != QLatin1String("Steam"));
}

PlayMode classify(const QVariantMap& session, const QVariantMap& metadata) {
  const QString source = session.value(QStringLiteral("source")).toString();
  if (metadata.value(QStringLiteral("online")).toBool() ||
      source.compare(QLatin1String("Battle.net"), Qt::CaseInsensitive) == 0)
    return PlayMode::Multiplayer;
  static const QSet<QString> onlineTags{
      QStringLiteral("online"), QStringLiteral("multiplayer"), QStringLiteral("mmo"),
      QStringLiteral("mmorpg"), QStringLiteral("online-only"), QStringLiteral("co-op"),
      QStringLiteral("coop"),   QStringLiteral("pvp")};
  for (const auto& tag : metadata.value(QStringLiteral("tags")).toStringList())
    if (onlineTags.contains(tag.trimmed().toLower())) return PlayMode::Multiplayer;
  // A console game's own modes describe the console's network, not the emulator's.
  if (isEmulator(source)) return PlayMode::SinglePlayer;
  for (const auto& genre : metadata.value(QStringLiteral("genres")).toStringList())
    if (sharedMode(genre)) return PlayMode::Multiplayer;
  static const QRegularExpression onlineSummary(
      QStringLiteral(R"(\bis an? (?:free-to-play )?(?:mmorpg|massively multiplayer(?:\s+online)?|online (?:role-playing|action|multiplayer|rpg|shooter|game))\b)"),
      QRegularExpression::CaseInsensitiveOption);
  if (onlineSummary.match(metadata.value(QStringLiteral("summary")).toString()).hasMatch())
    return PlayMode::Multiplayer;
  return fromNames(metadata.value(QStringLiteral("gameModes")).toStringList());
}

PlayMode fromSteam(const QByteArray& json, const QString& appId) {
  const auto entry = QJsonDocument::fromJson(json).object().value(appId).toObject();
  if (!entry.value(QLatin1String("success")).toBool()) return PlayMode::Unknown;
  const auto data = entry.value(QLatin1String("data")).toObject();
  // Steam's category ids do not change with the language: every kind of play with others,
  // plus Valve Anti-Cheat.
  static const QSet<int> shared{1, 8, 9, 20, 24, 27, 36, 37, 38, 39, 47, 48, 49};
  // Remote Play Together streams the picture to a friend. Half-Life 2 lists it and nothing
  // else shared, and pausing drops nobody.
  constexpr int kSinglePlayer = 2, kRemotePlayTogether = 44;
  QStringList names;
  bool solo = false;
  for (const auto& value : data.value(QLatin1String("categories")).toArray()) {
    const auto category = value.toObject();
    const int id = category.value(QLatin1String("id")).toInt();
    if (shared.contains(id)) return PlayMode::Multiplayer;
    if (id == kRemotePlayTogether) continue;
    solo = solo || id == kSinglePlayer;
    names.append(category.value(QLatin1String("description")).toString());
  }
  for (const auto& genre : data.value(QLatin1String("genres")).toArray())
    names.append(genre.toObject().value(QLatin1String("description")).toString());
  // A category or genre newer than this list still counts by its name.
  if (fromNames(names) == PlayMode::Multiplayer) return PlayMode::Multiplayer;
  return solo ? PlayMode::SinglePlayer : PlayMode::Unknown;
}

PlayMode fromGog(const QByteArray& json) {
  const auto embedded = QJsonDocument::fromJson(json).object().value(QLatin1String("_embedded")).toObject();
  QStringList names;
  for (const auto& feature : embedded.value(QLatin1String("features")).toArray()) {
    names.append(feature.toObject().value(QLatin1String("id")).toString());
    names.append(feature.toObject().value(QLatin1String("name")).toString());
  }
  return fromNames(names);
}

PlayMode fromXbox(const QByteArray& json, const QString& storeId) {
  for (const auto& value : QJsonDocument::fromJson(json).object().value(QLatin1String("Products")).toArray()) {
    const auto product = value.toObject();
    if (product.value(QLatin1String("ProductId")).toString().compare(storeId, Qt::CaseInsensitive) != 0) continue;
    QStringList names;
    for (const auto& attribute : product.value(QLatin1String("Properties")).toObject()
                                     .value(QLatin1String("Attributes")).toArray())
      names.append(attribute.toObject().value(QLatin1String("Name")).toString());
    return fromNames(names);
  }
  return PlayMode::Unknown;
}

PlayMode fromEpic(const QByteArray& json) {
  const auto catalog = QJsonDocument::fromJson(json).object().value(QLatin1String("data")).toObject()
                           .value(QLatin1String("Catalog")).toObject()
                           .value(QLatin1String("catalogOffers")).toObject();
  const auto offers = catalog.value(QLatin1String("elements")).toArray();
  bool solo = false;
  for (const auto& value : offers) {
    const auto offer = value.toObject();
    QStringList names;
    for (const auto& tag : offer.value(QLatin1String("tags")).toArray())
      // Players' own votes are tags too.
      if (tag.toObject().value(QLatin1String("groupName")).toString() == QLatin1String("feature"))
        names.append(tag.toObject().value(QLatin1String("name")).toString());
    const auto mode = names.contains(QLatin1String("Competitive")) ? PlayMode::Multiplayer : fromNames(names);
    if (mode == PlayMode::Multiplayer) return mode;
    // An expansion's tags say less than the game's own.
    solo = solo || (mode == PlayMode::SinglePlayer &&
                    offer.value(QLatin1String("offerType")).toString() == QLatin1String("BASE_GAME"));
  }
  // Part of the list cannot rule out multiplayer in the rest.
  if (catalog.value(QLatin1String("paging")).toObject().value(QLatin1String("total")).toInt(-1) != offers.size())
    return PlayMode::Unknown;
  return solo ? PlayMode::SinglePlayer : PlayMode::Unknown;
}

Connection connection(const Socket& socket, int firstRandomPort, int lastRandomPort) {
  if (loopback(socket.local) || loopback(socket.remote)) return Connection::None;
  const auto web = [](int port) { return port == 80 || port == 443; };
  if (!socket.udp) {
    // Established, or still connecting. A listening socket has nobody on it yet.
    const bool live = socket.state == 1 || socket.state == 2 || socket.state == 3;
    if (!live || unset(socket.remote)) return Connection::None;
    return web(socket.remotePort) ? Connection::Web : Connection::Playing;
  }
  // Name lookups, network time, and local device discovery.
  static const QSet<int> housekeeping{53, 123, 1900, 3702, 5353, 5355};
  if (housekeeping.contains(socket.localPort)) return Connection::None;
  if (!unset(socket.remote))
    return web(socket.remotePort) ? Connection::Web
           : housekeeping.contains(socket.remotePort) ? Connection::None : Connection::Playing;
  // Games mostly send from a UDP socket without connecting it. A port the game picked itself
  // is one others are told to reach.
  return socket.localPort >= firstRandomPort && socket.localPort <= lastRandomPort ? Connection::Idle
                                                                                   : Connection::Playing;
}

qint64 udpDatagrams(const QByteArray& snmp, const QByteArray& snmp6) {
  qint64 total = 0;
  QList<QByteArray> names;
  for (const auto& line : snmp.split('\n')) {
    if (!line.startsWith("Udp:")) continue;
    const auto fields = line.simplified().split(' ');
    if (names.isEmpty()) { names = fields; continue; }
    for (qsizetype i = 1; i < qMin(names.size(), fields.size()); ++i)
      if (names.at(i) == "InDatagrams" || names.at(i) == "OutDatagrams") total += fields.at(i).toLongLong();
  }
  for (const auto& line : snmp6.split('\n')) {
    const auto fields = line.simplified().split(' ');
    if (fields.size() == 2 && (fields.at(0) == "Udp6InDatagrams" || fields.at(0) == "Udp6OutDatagrams"))
      total += fields.at(1).toLongLong();
  }
  return total;
}

namespace {
QByteArray contents(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// A match sends and receives many times a second. A quiet computer moves a few a second.
bool udpBusy(qint64 pid) {
  constexpr int kSampleMs = 500, kBusy = 5;
  const QString base = QStringLiteral("/proc/%1/net/").arg(pid);
  const auto read = [&base] { return udpDatagrams(contents(base + QStringLiteral("snmp")), contents(base + QStringLiteral("snmp6"))); };
  const qint64 before = read();
  ::usleep(kSampleMs * 1000);
  return read() - before >= kBusy;
}
} // namespace

bool connectedNow(qint64 pid, Check check) {
  const auto range = contents(QStringLiteral("/proc/sys/net/ipv4/ip_local_port_range")).simplified().split(' ');
  const int first = range.value(0).toInt(), last = range.value(1).toInt();
  QHash<QString, qint64> idle; // A process holding an idle socket, per network namespace.
  const auto processes = ProcFs::listProcesses(true);
  auto pids = ProcFs::processTree(processes, pid);
  QSet<QString> prefixes;
  for (const auto& process : processes)
    if (pids.contains(process.pid) &&
        (!process.winePrefix.isEmpty() || ProcFs::isWindowsProgram(process.arguments.value(0))))
      prefixes.insert(canonicalPrefix(process.winePrefix));
  QSet<qint64> ignored;
  for (const auto& process : processes) {
    // Wine creates every Windows socket in its server, and the game's own process may never
    // show it.
    if (!prefixes.isEmpty() && process.comm.startsWith(QLatin1String("wineserver")) &&
        prefixes.contains(canonicalPrefix(process.winePrefix)))
      pids.insert(process.pid);
    // Gamescope hides its files because it holds a capability. It has no part in the game's network.
    if (ProcFs::isGamescope(process)) ignored.insert(process.pid);
  }
  QHash<QString, QHash<QByteArray, Socket>> tables;
  for (const qint64 target : std::as_const(pids)) {
    if (ignored.contains(target)) continue;
    const QString base = QStringLiteral("/proc/%1").arg(target);
    const QDir descriptors(base + QStringLiteral("/fd"));
    if (::access(QFile::encodeName(descriptors.path()).constData(), R_OK | X_OK) != 0) {
      if (ProcFs::processRunning(target)) return true;
      continue;
    }
    const QString network = QFile::symLinkTarget(base + QStringLiteral("/ns/net"));
    auto table = tables.find(network);
    if (table == tables.end()) table = tables.insert(network, socketTable(target));
    for (const auto& entry : descriptors.entryList(QDir::Files | QDir::System | QDir::Hidden)) {
      char link[64];
      const auto size = ::readlink(QFile::encodeName(descriptors.filePath(entry)).constData(), link, sizeof(link));
      const QByteArrayView name(link, qMax<ssize_t>(0, size));
      if (!name.startsWith("socket:[") || !name.endsWith(']')) continue;
      const auto socket = table->constFind(name.sliced(8, name.size() - 9).toByteArray());
      if (socket == table->cend()) continue;
      const auto kind = connection(*socket, first, last);
      if (kind == Connection::Playing || (check == Check::Any && kind != Connection::None)) return true;
      if (kind == Connection::Idle && check == Check::Usual) idle.insert(network, target);
    }
  }
  return std::any_of(idle.cbegin(), idle.cend(), udpBusy);
}

} // namespace PauseSafety
