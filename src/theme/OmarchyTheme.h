#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>

class OmarchyTheme final : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool omarchyAvailable READ omarchyAvailable NOTIFY themeChanged)
  Q_PROPERTY(QString themeName READ themeName NOTIFY themeChanged)
  Q_PROPERTY(QString mode READ mode NOTIFY themeChanged)
  Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY themeChanged)
  Q_PROPERTY(int cornerRadius READ cornerRadius NOTIFY geometryChanged)
  Q_PROPERTY(int gapsOut READ gapsOut NOTIFY geometryChanged)
  Q_PROPERTY(qreal surfaceAlpha READ surfaceAlpha NOTIFY themeChanged)
  Q_PROPERTY(QColor accent READ accent NOTIFY themeChanged)
  Q_PROPERTY(QColor selection READ selection NOTIFY themeChanged)
  Q_PROPERTY(QColor muted READ muted NOTIFY themeChanged)
  Q_PROPERTY(QColor background READ background NOTIFY themeChanged)
  Q_PROPERTY(QColor darkBackground READ darkBackground NOTIFY themeChanged)
  Q_PROPERTY(QColor darkerBackground READ darkerBackground NOTIFY themeChanged)
  Q_PROPERTY(QColor lighterBackground READ lighterBackground NOTIFY themeChanged)
  Q_PROPERTY(QColor foreground READ foreground NOTIFY themeChanged)
  Q_PROPERTY(QColor darkForeground READ darkForeground NOTIFY themeChanged)
  Q_PROPERTY(QColor lightForeground READ lightForeground NOTIFY themeChanged)
  Q_PROPERTY(QColor brightForeground READ brightForeground NOTIFY themeChanged)
  Q_PROPERTY(QColor mutedText READ mutedText NOTIFY themeChanged)
  Q_PROPERTY(QColor focusRing READ focusRing NOTIFY themeChanged)
  Q_PROPERTY(QColor red READ red NOTIFY themeChanged)
  Q_PROPERTY(QColor destructive READ destructive NOTIFY themeChanged)
  Q_PROPERTY(QColor yellow READ yellow NOTIFY themeChanged)
  Q_PROPERTY(QColor green READ green NOTIFY themeChanged)
  Q_PROPERTY(QColor cyan READ cyan NOTIFY themeChanged)
  Q_PROPERTY(QColor blue READ blue NOTIFY themeChanged)
  Q_PROPERTY(QColor magenta READ magenta NOTIFY themeChanged)

public:
  explicit OmarchyTheme(QObject* parent = nullptr);
  OmarchyTheme(QString stateHome, QString configHome, QObject* parent = nullptr);
  ~OmarchyTheme() override;

  [[nodiscard]] bool omarchyAvailable() const;
  [[nodiscard]] QString themeName() const;
  [[nodiscard]] QString mode() const;
  [[nodiscard]] QString fontFamily() const;
  [[nodiscard]] int cornerRadius() const;
  [[nodiscard]] int gapsOut() const;
  [[nodiscard]] qreal surfaceAlpha() const;

  [[nodiscard]] QColor accent() const;
  [[nodiscard]] QColor selection() const;
  [[nodiscard]] QColor muted() const;
  [[nodiscard]] QColor background() const;
  [[nodiscard]] QColor darkBackground() const;
  [[nodiscard]] QColor darkerBackground() const;
  [[nodiscard]] QColor lighterBackground() const;
  [[nodiscard]] QColor foreground() const;
  [[nodiscard]] QColor darkForeground() const;
  [[nodiscard]] QColor lightForeground() const;
  [[nodiscard]] QColor brightForeground() const;
  [[nodiscard]] QColor mutedText() const;
  // The keyboard and controller focus ring. It keeps the accent when that stands out at 3:1
  // against every app surface and otherwise falls back to a theme or black/white color that does.
  [[nodiscard]] QColor focusRing() const;
  [[nodiscard]] QColor red() const;
  // The fill for confirmations that cannot be undone. It keeps the theme red when that is
  // clearly red and clearly apart from the accent, and otherwise uses a fixed red, since some
  // themes set red to a green, blue or grey, or to nearly the accent itself.
  [[nodiscard]] QColor destructive() const;
  [[nodiscard]] QColor yellow() const;
  [[nodiscard]] QColor green() const;
  [[nodiscard]] QColor cyan() const;
  [[nodiscard]] QColor blue() const;
  [[nodiscard]] QColor magenta() const;

  // A text color for labels drawn on an opaque fill, such as status pills. It keeps a theme
  // color when that reaches WCAG AA (4.5:1) and otherwise uses black or white.
  Q_INVOKABLE QColor readableOn(const QColor& fill) const;
  [[nodiscard]] static double contrastRatio(const QColor& first, const QColor& second);

  Q_INVOKABLE void reload();

signals:
  void themeChanged();
  void geometryChanged();

private:
  using Values = QHash<QString, QString>;

  [[nodiscard]] QString currentRoot() const;
  [[nodiscard]] QString themeRoot() const;
  [[nodiscard]] static Values readSimpleToml(const QString& path);
  [[nodiscard]] static Values resolvedValues(Values values);
  [[nodiscard]] static qreal readSectionAlpha(const QString& path, const QString& section,
                                              const QString& key, qreal fallback);
  [[nodiscard]] static QColor parsedColor(const Values& values, const QString& key,
                                          const QColor& fallback);
  [[nodiscard]] static QString resolvedMonospaceFamily();
  [[nodiscard]] QColor resolveFocusRing() const;
  void applyFallback();
  void applyValues(const Values& values);
  void refreshHyprlandMetrics();
  void refreshWatchPaths();
  void scheduleReload();

  QString m_stateHome;
  QString m_configHome;
  QFileSystemWatcher m_watcher;
  QTimer m_reloadTimer;

  struct ThemeState {
    bool omarchyAvailable = false;
    QString themeName = QStringLiteral("Omakade Dark");
    QString mode = QStringLiteral("dark");
    QString fontFamily = QStringLiteral("monospace");
    qreal surfaceAlpha = 0.82;

    QColor accent;
    QColor selection;
    QColor muted;
    QColor background;
    QColor darkBackground;
    QColor darkerBackground;
    QColor lighterBackground;
    QColor foreground;
    QColor darkForeground;
    QColor lightForeground;
    QColor brightForeground;
    QColor mutedText;
    QColor red;
    QColor yellow;
    QColor green;
    QColor cyan;
    QColor blue;
    QColor magenta;

    bool operator==(const ThemeState&) const = default;
  };

  ThemeState m_theme;
  QColor m_focusRing;
  int m_cornerRadius = 10;
  int m_gapsOut = 5;
};
