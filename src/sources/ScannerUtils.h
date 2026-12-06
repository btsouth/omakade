#pragma once

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>

namespace ScannerUtils {

inline QString sidecarCover(const QString& filePath) {
  const QFileInfo info(filePath);
  const QString stem = info.absolutePath() + QLatin1Char('/') + info.completeBaseName();
  for (const QString& extension :
       {QStringLiteral(".png"), QStringLiteral(".jpg"), QStringLiteral(".jpeg")}) {
    if (QFileInfo::exists(stem + extension)) {
      return stem + extension;
    }
  }
  return {};
}

inline QString expandHomePath(QString path, bool expandEnvHome = false) {
  path = path.trimmed();
  if (path.startsWith(QStringLiteral("~/"))) {
    path.replace(0, 1, QDir::homePath());
  } else if (expandEnvHome && path.startsWith(QStringLiteral("$HOME/"))) {
    path.replace(0, 5, QDir::homePath());
  }
  return path.isEmpty() ? QString{} : QDir::cleanPath(path);
}

inline QString cleanFileTitle(const QString& fileName, bool moveTrailingArticle = true) {
  static const QRegularExpression bracketed(QStringLiteral("\\[.*?\\]"));
  static const QRegularExpression parenthesized(QStringLiteral("\\(.*?\\)"));
  QString name = QFileInfo(fileName).completeBaseName();
  name.remove(bracketed);
  name.remove(parenthesized);
  if (moveTrailingArticle) {
    static const QRegularExpression trailingArticle(
        QStringLiteral("^(.+?), (The|A|An)( - .*)?$"));
    const QRegularExpressionMatch match = trailingArticle.match(name.simplified());
    if (match.hasMatch()) {
      name = match.captured(2) + QLatin1Char(' ') + match.captured(1) + match.captured(3);
    }
  }
  return name.simplified();
}

} // namespace ScannerUtils
