#pragma once

#include <QByteArray>
#include <QPair>
#include <QString>
#include <QVector>

namespace SonyDiscFormat {
constexpr qint64 kMaximumSfoBytes = 4 * 1024 * 1024;

[[nodiscard]] QByteArray boundedReadFile(const QString& path, qint64 limit, bool* okay);
[[nodiscard]] QVector<QPair<QString, QString>> parseParamSfoEntries(const QByteArray& bytes);
[[nodiscard]] QByteArray readIsoEntry(const QString& isoPath, const QString& directoryName,
                                      const QString& fileName, qint64 maxBytes = kMaximumSfoBytes);
} // namespace SonyDiscFormat
