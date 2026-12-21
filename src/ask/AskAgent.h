#pragma once

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

// Ask: the guide's "What now?" sends a single screenshot of the paused game to the
// user's default Omarchy coding agent (`omarchy default agent`) and shows the answer
// on the guide card. Off until turned on in Settings > Ask.
namespace AskAgent {

struct Agent {
  QString id;
  QString name;
  bool supported = false;
  bool canLookUp = false;
  [[nodiscard]] bool valid() const { return !id.isEmpty(); }
  bool operator==(const Agent&) const = default;
};

[[nodiscard]] Agent defaultAgent(const QString& home);
[[nodiscard]] Agent named(const QString& id);

// ask = true in Omakade's config.toml. Off unless explicitly enabled by the user.
[[nodiscard]] bool enabled(const QString& configContents);
[[nodiscard]] bool enabledIn(const QString& configPath);

enum class Mode { Next, FollowUp, Lookup };

struct Turn {
  QString role; // "user" or "assistant"
  QString text;
  bool operator==(const Turn&) const = default;
};

struct Question {
  QString title;
  QString platform;
  Mode mode = Mode::Next;
  QString imagePath;
  QString earlier;
  QString context;
  QString userQuestion;
  QList<Turn> history;
};

[[nodiscard]] QString prompt(const Question& question);

struct Command {
  QString program;
  QStringList arguments;
  QByteArray input;
};

[[nodiscard]] Command command(const Agent& agent, const QString& program, const QString& workDir,
                              const Question& question);

// Scrubs a parent process environment down to the minimal allowlist needed to invoke
// the CLI agent, stripping desktop session sockets, SSH agent, DBus, and unrelated tokens.
[[nodiscard]] QProcessEnvironment scrubbedEnvironment(const QProcessEnvironment& source);

struct Reply {
  bool done = false;
  bool policyViolation = false;
  QString answer;
  QString error;
};

// Reads output emitted so far and fails closed if the agent exposes or invokes
// unexpected tools or MCP servers for the requested mode.
[[nodiscard]] Reply read(const Agent& agent, const QByteArray& output, Mode mode = Mode::Next);

// Verifies that the installed CLI's `--version` output is a supported version whose
// sandboxing and tool-disabling flags are known to work as expected.
[[nodiscard]] bool supportedVersionOutput(const Agent& agent, const QString& versionOutput);

[[nodiscard]] QString plain(const QString& text);

} // namespace AskAgent
