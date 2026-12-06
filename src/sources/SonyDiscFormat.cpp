#include "sources/SonyDiscFormat.h"

#include <QFile>
#include <QtEndian>
#include <limits>

namespace {
constexpr int kIsoSectorSize = 2048;
constexpr quint16 kPsfUtf8 = 0x0204;
constexpr quint16 kPsfUtf8Legacy = 0x0004;
constexpr quint16 kPsfUtf16 = 0x0202;
constexpr int kMaximumSfoEntries = 4096;

bool readU32(const QByteArray& bytes, int offset, quint32* value) {
  if (offset < 0 || offset + 4 > bytes.size()) {
    return false;
  }
  *value = qFromLittleEndian<quint32>(
      reinterpret_cast<const uchar*>(bytes.constData() + offset));
  return true;
}

QByteArray isoRead(QFile& file, quint32 lba, qint64 size) {
  if (lba > std::numeric_limits<quint32>::max() / kIsoSectorSize || size < 0 ||
      size > SonyDiscFormat::kMaximumSfoBytes * 16) {
    return {};
  }
  const qint64 offset = static_cast<qint64>(lba) * kIsoSectorSize;
  if (offset < 0 || offset + size > file.size() || !file.seek(offset)) {
    return {};
  }
  return file.read(size);
}

QByteArray isoFindEntry(QFile& file, const QByteArray& directoryRecord,
                        const QString& wantedName) {
  if (directoryRecord.size() < 34) {
    return {};
  }
  const quint32 lba = qFromLittleEndian<quint32>(
      reinterpret_cast<const uchar*>(directoryRecord.constData() + 2));
  const quint32 length = qFromLittleEndian<quint32>(
      reinterpret_cast<const uchar*>(directoryRecord.constData() + 10));
  if (length == 0 || length > 16 * 1024 * 1024) {
    return {};
  }
  const QByteArray directory = isoRead(file, lba, length);
  if (directory.size() != static_cast<int>(length)) {
    return {};
  }
  int offset = 0;
  while (offset < directory.size()) {
    const quint8 recordLength = static_cast<quint8>(directory.at(offset));
    if (recordLength == 0) {
      offset = ((offset / kIsoSectorSize) + 1) * kIsoSectorSize;
      continue;
    }
    if (offset + recordLength > directory.size() || recordLength < 34) {
      return {};
    }
    const QByteArray record = directory.mid(offset, recordLength);
    const int nameLength = static_cast<quint8>(record.at(32));
    if (nameLength <= 0 || 33 + nameLength > record.size()) {
      return {};
    }
    QString name = QString::fromLatin1(record.mid(33, nameLength));
    const int version = name.indexOf(QLatin1Char(';'));
    if (version >= 0) {
      name.truncate(version);
    }
    if (name.compare(wantedName, Qt::CaseInsensitive) == 0) {
      return record;
    }
    offset += recordLength;
  }
  return {};
}
} // namespace

namespace SonyDiscFormat {

QByteArray boundedReadFile(const QString& path, qint64 limit, bool* okay) {
  *okay = false;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > limit) {
    return {};
  }
  const QByteArray bytes = file.readAll();
  *okay = bytes.size() <= limit;
  return bytes;
}

bool parseParamSfo(
    const QByteArray& bytes,
    const std::function<void(const QString& key, const QString& value)>& onEntry) {
  if (bytes.size() < 20 || bytes.left(4) != QByteArrayLiteral("\x00PSF")) {
    return false;
  }
  quint32 keyTable = 0;
  quint32 dataTable = 0;
  quint32 count = 0;
  if (!readU32(bytes, 8, &keyTable) || !readU32(bytes, 12, &dataTable) ||
      !readU32(bytes, 16, &count) || count > kMaximumSfoEntries ||
      keyTable > static_cast<quint32>(bytes.size()) ||
      dataTable > static_cast<quint32>(bytes.size()) ||
      count > static_cast<quint32>((bytes.size() - 20) / 16)) {
    return false;
  }
  for (quint32 index = 0; index < count; ++index) {
    const int entry = 20 + static_cast<int>(index) * 16;
    const quint16 keyOffset =
        qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(bytes.constData() + entry));
    const quint16 format = qFromLittleEndian<quint16>(
        reinterpret_cast<const uchar*>(bytes.constData() + entry + 2));
    quint32 length = 0;
    quint32 dataOffset = 0;
    if (!readU32(bytes, entry + 4, &length) || !readU32(bytes, entry + 12, &dataOffset)) {
      return false;
    }
    const qint64 keyStart = static_cast<qint64>(keyTable) + keyOffset;
    if (keyStart < keyTable || keyStart >= bytes.size()) {
      return false;
    }
    const qint64 keyEnd = bytes.indexOf('\0', static_cast<int>(keyStart));
    const qint64 valueStart = static_cast<qint64>(dataTable) + dataOffset;
    if (keyEnd < 0 || valueStart < dataTable ||
        length > static_cast<quint32>(bytes.size()) || valueStart + length > bytes.size()) {
      return false;
    }
    const QString key = QString::fromUtf8(
        bytes.mid(static_cast<int>(keyStart), static_cast<int>(keyEnd - keyStart)));
    QString value;
    if (format == kPsfUtf8 || format == kPsfUtf8Legacy) {
      value = QString::fromUtf8(
          bytes.mid(static_cast<int>(valueStart), static_cast<int>(length)));
    } else if (format == kPsfUtf16) {
      for (quint32 offset = 0; offset + 1 < length; offset += 2) {
        const quint16 code = qFromLittleEndian<quint16>(
            reinterpret_cast<const uchar*>(bytes.constData() + valueStart + offset));
        if (code == 0) {
          break;
        }
        value.append(QChar(code));
      }
    } else {
      continue;
    }
    const int nul = value.indexOf(QChar::Null);
    onEntry(key, nul < 0 ? value : value.left(nul));
  }
  return true;
}

QByteArray readIsoEntry(const QString& isoPath, const QString& directoryName,
                        const QString& fileName, qint64 maxBytes) {
  QFile file(isoPath);
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }
  const QByteArray descriptor = isoRead(file, 16, kIsoSectorSize);
  if (descriptor.size() != kIsoSectorSize || descriptor.mid(1, 5) != QByteArrayLiteral("CD001")) {
    return {};
  }
  const QByteArray rootRecord = descriptor.mid(156, 34);
  const QByteArray directory = isoFindEntry(file, rootRecord, directoryName);
  if (directory.isEmpty()) {
    return {};
  }
  const QByteArray record = isoFindEntry(file, directory, fileName);
  if (record.size() < 34) {
    return {};
  }
  const quint32 lba = qFromLittleEndian<quint32>(
      reinterpret_cast<const uchar*>(record.constData() + 2));
  const quint32 length = qFromLittleEndian<quint32>(
      reinterpret_cast<const uchar*>(record.constData() + 10));
  if (length == 0 || length > maxBytes) {
    return {};
  }
  const QByteArray bytes = isoRead(file, lba, length);
  return bytes.size() == static_cast<int>(length) ? bytes : QByteArray{};
}

} // namespace SonyDiscFormat
