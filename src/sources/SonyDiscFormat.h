#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace SonyDiscFormat {
constexpr qint64 kMaximumSfoBytes = 4 * 1024 * 1024;

[[nodiscard]] QByteArray boundedReadFile(const QString& path, qint64 limit, bool* okay);
[[nodiscard]] QHash<QString, QString> parseParamSfoEntries(const QByteArray& bytes);
[[nodiscard]] QByteArray readIsoEntry(const QString& isoPath, const QString& directoryName,
                                      const QString& fileName, qint64 maxBytes = kMaximumSfoBytes);
} // namespace SonyDiscFormat
