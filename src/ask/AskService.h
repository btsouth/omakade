#pragma once

#include "ask/AskAgent.h"

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QVariantMap>

#include <functional>

// Runs the guide's "What now?" questions on omakade-sessiond's guide thread with private
// non-symlink runtime storage, a scrubbed environment, fail-closed tool assertions, and
// guaranteed screenshot cleanup on every terminal path.
class AskService final : public QObject {
  Q_OBJECT

public:
  struct Environment {
    QString home;
    QString configPath;
    // Private 0700 non-symlink runtime folder ($XDG_RUNTIME_DIR/omakade/ask).
    // Empty disables Ask (never falls back to predictable /tmp).
    QString folder;
    QProcessEnvironment process;
    std::function<qint64()> now = [] { return QDateTime::currentSecsSinceEpoch(); };
    int timeoutMs = 60000;
    int exitGraceMs = 5000;
    // Maximum time a follow-up lookup screenshot is retained before automatic deletion (5 min).
    int shotTtlMs = 5 * 60 * 1000;
    std::function<bool(qint64 pid, qint64 procStart)> alive;
  };

  struct Game {
    qint64 pid = 0;
    qint64 procStart = -1;
    QString source;
    QString runner;
    QString appId;
    QString sessionPath;
    QString winePrefix;
    QString title;
    QString platform;
    int totalPlaytimeMinutes = 0;
    int recordedPlaytimeMinutes = 0;
    int sessionMinutes = 0;
    int achievementsUnlocked = 0;
    int achievementsTotal = 0;
    QStringList recentAchievements;
    [[nodiscard]] bool sameProcess(const Game& other) const {
      return pid == other.pid && procStart == other.procStart;
    }
    [[nodiscard]] bool sameIdentity(const Game& other) const {
      return sameProcess(other) && source == other.source && runner == other.runner &&
             appId == other.appId && title == other.title;
    }
    [[nodiscard]] QString formattedContext() const;
  };

  explicit AskService(Environment environment, QObject* parent = nullptr);
  ~AskService() override;

  [[nodiscard]] static Environment defaultEnvironment();
  [[nodiscard]] static Game gameFrom(const QVariantMap& session, const QVariantMap& metadata);
  // Removes a single Ask capture file only after verifying the full non-symlink, owner-only
  // runtime directory chain and generated filename allowlist.
  static bool removeSafeShotFile(const QString& rootFolder, const QString& path);

  [[nodiscard]] QString shotFolder() const;
  [[nodiscard]] bool isEnabled() const { return m_enabled; }
  [[nodiscard]] QString configPath() const { return m_environment.configPath; }
  void forceReload();
  void follow(const Game& game);
  // Explicitly invalidates the active game and conversation (e.g. when switching to a
  // window-only session with no process identity, where follow({}) must preserve transient
  // empty snapshots for a still-running native game).
  void clearActiveGame();
  bool ask(const QString& mode, const QString& image = {}, const QString& question = {});
  void clearConversation();
  void setConversationHistory(const Game& game, const QList<AskAgent::Turn>& turns,
                              quint64 generation);
  [[nodiscard]] QJsonObject guideStatus() const;

signals:
  void statusChanged();
  void gameChanged(const AskService::Game& game, quint64 generation);
  void answerRecorded(const AskService::Game& game, const QString& question,
                      const QString& answer, const QString& mode);
  void conversationCleared(const AskService::Game& game);
  void disabled();

private:
  void reload();
  void reset();
  void finish(const AskAgent::Reply& reply, const QString& fallbackError);
  void stopProcess(bool now);
  void signalLater(qint64 group, int signal, int delayMs);
  void dropImage();
  [[nodiscard]] bool storageReady() const;
  [[nodiscard]] bool available() const;
  [[nodiscard]] QString acceptedImage(const QString& path) const;
  [[nodiscard]] QString program() const;
  [[nodiscard]] bool verifySupportedCli(const QString& programPath, QString* error);

  Environment m_environment;
  bool m_enabled = false;
  AskAgent::Agent m_agent;
  Game m_game;
  QString m_state = QStringLiteral("ready");
  AskAgent::Mode m_mode = AskAgent::Mode::Next;
  QString m_text, m_image, m_pendingQuestion;
  QList<AskAgent::Turn> m_turns;
  qint64 m_started = 0, m_at = 0;
  QPointer<QProcess> m_process;
  QByteArray m_output, m_errors;
  QTimer m_deadline;
  QTimer m_shotTtl;
  QString m_verifiedCliKey;
  bool m_verifiedCliOk = false;
  quint64 m_historyGen = 0;
};
