#pragma once

#include <QByteArray>
#include <QString>
#include <functional>

namespace SonyDiscFormat {
constexpr qint64 kMaximumSfoBytes = 4 * 1024 * 1024;

[[nodiscard]] QByteArray boundedReadFile(const QString& path, qint64 limit, bool* okay);
[[nodiscard]] bool parseParamSfo(
    const QByteArray& bytes,
    const std::function<void(const QString& key, const QString& value)>& onEntry);
[[nodiscard]] QByteArray readIsoEntry(const QString& isoPath, const QString& directoryName,
                                      const QString& fileName, qint64 maxBytes = kMaximumSfoBytes);
} // namespace SonyDiscFormat
