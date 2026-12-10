#include "achievements/RetroAchievementsHasher.h"

#include <QCryptographicHash>
#include <QFile>
#include <QScopeGuard>

#include <array>
#include <zip.h>

namespace {
constexpr qint64 kMaximumHashableBytes = 512LL * 1024 * 1024;

QString normalized(const QString& value) {
  QString out;
  out.reserve(value.size());
  for (const QChar& character : value) {
    if (character.isLetterOrNumber()) {
      out.append(character.toLower());
    } else if (!out.isEmpty() && !out.endsWith(QLatin1Char(' '))) {
      out.append(QLatin1Char(' '));
    }
  }
  return out.trimmed();
}

struct ConsoleRule {
  const char* keyword;
  const char* raConsoleName;
  RetroAchievementsHashRule rule;
};

// Checked in order; more specific keywords (e.g. "game boy advance") must precede the shorter
// ones they would otherwise also match (e.g. "game boy"). Keywords are chosen to avoid colliding
// with unrelated console names (e.g. "genesis" contains "nes", so bare "nes" is never used here).
constexpr ConsoleRule kRules[] = {
    {"game boy advance", "Game Boy Advance", RetroAchievementsHashRule::WholeFileMd5},
    {"gba", "Game Boy Advance", RetroAchievementsHashRule::WholeFileMd5},
    {"game boy color", "Game Boy Color", RetroAchievementsHashRule::WholeFileMd5},
    {"gbc", "Game Boy Color", RetroAchievementsHashRule::WholeFileMd5},
    {"game boy", "Game Boy", RetroAchievementsHashRule::WholeFileMd5},
    {"super nintendo", "Super Nintendo Entertainment System",
     RetroAchievementsHashRule::SnesHeaderStrip},
    {"super famicom", "Super Nintendo Entertainment System",
     RetroAchievementsHashRule::SnesHeaderStrip},
    {"snes", "Super Nintendo Entertainment System", RetroAchievementsHashRule::SnesHeaderStrip},
    {"nintendo entertainment system", "Nintendo Entertainment System",
     RetroAchievementsHashRule::NesHeaderStrip},
    {"famicom", "Nintendo Entertainment System", RetroAchievementsHashRule::NesHeaderStrip},
    {"virtual boy", "Virtual Boy", RetroAchievementsHashRule::WholeFileMd5},
    {"mega drive", "Genesis/Mega Drive", RetroAchievementsHashRule::WholeFileMd5},
    {"genesis", "Genesis/Mega Drive", RetroAchievementsHashRule::WholeFileMd5},
    {"master system", "Master System", RetroAchievementsHashRule::WholeFileMd5},
    {"game gear", "Game Gear", RetroAchievementsHashRule::WholeFileMd5},
    {"atari 7800", "Atari 7800", RetroAchievementsHashRule::Atari7800HeaderStrip},
    {"7800", "Atari 7800", RetroAchievementsHashRule::Atari7800HeaderStrip},
    {"lynx", "Atari Lynx", RetroAchievementsHashRule::AtariLynxHeaderStrip},
    {"atari 2600", "Atari 2600", RetroAchievementsHashRule::WholeFileMd5},
    {"2600", "Atari 2600", RetroAchievementsHashRule::WholeFileMd5},
    {"pc engine", "PC Engine", RetroAchievementsHashRule::PcEngineHeaderStrip},
    {"turbografx", "PC Engine", RetroAchievementsHashRule::PcEngineHeaderStrip},
    {"turbo grafx", "PC Engine", RetroAchievementsHashRule::PcEngineHeaderStrip},
    {"wonderswan color", "WonderSwan Color", RetroAchievementsHashRule::WholeFileMd5},
    {"wonderswan", "WonderSwan", RetroAchievementsHashRule::WholeFileMd5},
    {"neo geo pocket color", "Neo Geo Pocket Color", RetroAchievementsHashRule::WholeFileMd5},
    {"neo geo pocket", "Neo Geo Pocket", RetroAchievementsHashRule::WholeFileMd5},
    {"colecovision", "ColecoVision", RetroAchievementsHashRule::WholeFileMd5},
    {"vectrex", "Vectrex", RetroAchievementsHashRule::WholeFileMd5},
    {"intellivision", "Intellivision", RetroAchievementsHashRule::WholeFileMd5},
    {"odyssey", "Odyssey2", RetroAchievementsHashRule::WholeFileMd5},
    {"msx2", "MSX2", RetroAchievementsHashRule::WholeFileMd5},
    {"msx", "MSX", RetroAchievementsHashRule::WholeFileMd5},
    {"pokemon mini", "Pokemon Mini", RetroAchievementsHashRule::WholeFileMd5},
    {"channel f", "Fairchild Channel F", RetroAchievementsHashRule::WholeFileMd5},
};

struct ContentLocation {
  QString archivePath;
  QString innerPath;
};

// RetroArch stores archived content as "archive.zip#inner/path.rom" (see
// RetroArchScanner::runtimeFileName for the same convention). An empty innerPath means the
// content isn't archived at all.
ContentLocation locate(const QString& contentPath) {
  const qsizetype marker = contentPath.lastIndexOf(QLatin1Char('#'));
  if (marker < 0) {
    return {.archivePath = contentPath, .innerPath = {}};
  }
  return {.archivePath = contentPath.left(marker), .innerPath = contentPath.mid(marker + 1)};
}

qint64 headerBytes(RetroAchievementsHashRule rule, qint64 size, QByteArrayView prefix) {
  switch (rule) {
  case RetroAchievementsHashRule::WholeFileMd5:
    return 0;
  case RetroAchievementsHashRule::NesHeaderStrip:
    return prefix.startsWith(QByteArrayView("NES\x1A", 4)) ? 16 : 0;
  case RetroAchievementsHashRule::SnesHeaderStrip:
    // SNES dumps can have a 512-byte copier header before their 8 KiB banks.
    return size % 0x2000 == 512 ? 512 : 0;
  case RetroAchievementsHashRule::PcEngineHeaderStrip:
    return size % 0x20000 == 512 ? 512 : 0;
  case RetroAchievementsHashRule::Atari7800HeaderStrip:
    return prefix.startsWith(QByteArrayView("\x01" "ATARI7800", 10)) ? 128 : 0;
  case RetroAchievementsHashRule::AtariLynxHeaderStrip:
    return prefix.startsWith(QByteArrayView("LYNX\0", 5)) ? 64 : 0;
  case RetroAchievementsHashRule::Unsupported:
    return 0;
  }
  return 0;
}

template <typename Read>
std::optional<QByteArray> hashContent(qint64 size, RetroAchievementsHashRule rule, Read read) {
  if (size < 0 || size > kMaximumHashableBytes)
    return std::nullopt;

  QCryptographicHash hash(QCryptographicHash::Md5);
  std::array<char, 64 * 1024> buffer;
  qint64 offset = 0;
  while (offset < size) {
    const qint64 length = qMin<qint64>(size - offset, buffer.size());
    for (qint64 filled = 0; filled < length;) {
      const qint64 count = read(buffer.data() + filled, length - filled);
      if (count <= 0)
        return std::nullopt;
      filled += count;
    }
    const QByteArrayView chunk(buffer.data(), length);
    const qint64 skip = offset == 0 ? headerBytes(rule, size, chunk.first(qMin<qint64>(length, 10)))
                                    : 0;
    if (skip > size)
      return std::nullopt;
    hash.addData(chunk.sliced(skip));
    offset += length;
  }
  // Require exactly the advertised length and let libzip report any final read/CRC error.
  if (read(buffer.data(), 1) != 0)
    return std::nullopt;
  return hash.result().toHex();
}

std::optional<QByteArray> hashZipEntry(const ContentLocation& location,
                                     RetroAchievementsHashRule rule) {
  zip_t* archive = zip_open(location.archivePath.toUtf8().constData(), ZIP_RDONLY, nullptr);
  if (archive == nullptr)
    return std::nullopt;
  const auto closeArchive = qScopeGuard([archive] { zip_discard(archive); });

  zip_stat_t stat;
  zip_stat_init(&stat);
  const QByteArray innerPathUtf8 = location.innerPath.toUtf8();
  if (zip_stat(archive, innerPathUtf8.constData(), 0, &stat) != 0 ||
      (stat.valid & ZIP_STAT_SIZE) == 0 ||
      stat.size > static_cast<zip_uint64_t>(kMaximumHashableBytes))
    return std::nullopt;

  zip_file_t* entry = zip_fopen(archive, innerPathUtf8.constData(), 0);
  if (entry == nullptr)
    return std::nullopt;
  const auto closeEntry = qScopeGuard([entry] { zip_fclose(entry); });
  return hashContent(static_cast<qint64>(stat.size), rule, [entry](char* data, qint64 count) {
    return zip_fread(entry, data, static_cast<zip_uint64_t>(count));
  });
}
} // namespace

RetroAchievementsConsole RetroAchievementsHasher::consoleFor(const QString& playlistDbName) {
  const QString key = normalized(playlistDbName);
  if (!key.isEmpty()) {
    for (const ConsoleRule& candidate : kRules) {
      if (key.contains(QLatin1String(candidate.keyword))) {
        return {.raConsoleName = QString::fromLatin1(candidate.raConsoleName),
                .rule = candidate.rule};
      }
    }
  }
  return {.raConsoleName = {}, .rule = RetroAchievementsHashRule::Unsupported};
}

std::optional<QByteArray> RetroAchievementsHasher::hashFile(const QString& contentPath,
                                                             RetroAchievementsHashRule rule) {
  if (rule == RetroAchievementsHashRule::Unsupported) {
    return std::nullopt;
  }
  const ContentLocation location = locate(contentPath);
  if (!location.innerPath.isEmpty())
    return hashZipEntry(location, rule);
  QFile file(location.archivePath);
  if (!file.open(QIODevice::ReadOnly))
    return std::nullopt;
  return hashContent(file.size(), rule, [&file](char* data, qint64 count) {
    return file.read(data, count);
  });
}
