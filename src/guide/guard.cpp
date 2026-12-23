#include "guide/GuidePause.h"
#include "guide/GuideAnr.h"
#include "guide/PauseSafety.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace {
volatile sig_atomic_t interrupted = 0;
volatile sig_atomic_t signalWriteFd = -1;

void interrupt(int) {
  const int savedError = errno;
  interrupted = 1;
  const char wake = 1;
  if (signalWriteFd >= 0) (void)::write(signalWriteFd, &wake, sizeof(wake));
  errno = savedError;
}

bool ownerReady(int signalReadFd, int timeoutMs) {
  const QDeadlineTimer deadline = timeoutMs < 0 ? QDeadlineTimer(QDeadlineTimer::Forever)
                                                : QDeadlineTimer(timeoutMs);
  pollfd fds[] = {{STDIN_FILENO, POLLIN, 0}, {signalReadFd, POLLIN, 0}};
  while (!interrupted) {
    const int result = ::poll(fds, 2, static_cast<int>(deadline.remainingTime()));
    if (result < 0 && errno == EINTR) continue;
    return result > 0 && !interrupted && fds[1].revents == 0 &&
           (fds[0].revents & (POLLIN | POLLHUP));
  }
  return false;
}
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  int signalPipe[2];
  if (::pipe2(signalPipe, O_CLOEXEC | O_NONBLOCK) < 0) return 1;
  const auto closeSignalPipe = qScopeGuard([&] {
    signalWriteFd = -1;
    ::close(signalPipe[0]);
    ::close(signalPipe[1]);
  });
  signalWriteFd = signalPipe[1];
  struct sigaction action {};
  action.sa_handler = interrupt;
  ::sigemptyset(&action.sa_mask);
  ::sigaction(SIGTERM, &action, nullptr);
  ::sigaction(SIGINT, &action, nullptr);
  ::signal(SIGPIPE, SIG_IGN);
  GuidePause paused;
  QString anrToken;
  const auto environment = QProcessEnvironment::systemEnvironment();
  const auto resume = [&] { paused.resume(); GuideAnr::release(anrToken, environment); anrToken.clear(); };
  const auto cleanup = qScopeGuard(resume);
  QByteArray pending;
  while (ownerReady(signalPipe[0], -1)) {
    char buffer[4096];
    const auto count = ::read(STDIN_FILENO, buffer, sizeof(buffer));
    if (count <= 0) break;
    pending.append(buffer, count);
    if (pending.size() > 8192) break;
    while (!interrupted && pending.contains('\n')) {
      const auto end = pending.indexOf('\n');
      const auto request = QJsonDocument::fromJson(pending.left(end)).object();
      pending.remove(0, end + 1);
      QString error;
      bool ok = true, online = false;
      if (request.value("action") == "pause") {
        resume();
        online = request.value("unlessOnline").toBool() &&
                 PauseSafety::connectedNow(request.value("pid").toInteger(),
                                           request.value("anyConnection").toBool() ? PauseSafety::Check::Any
                                           : request.value("ignoreIdle").toBool() ? PauseSafety::Check::IgnoreIdle
                                                                                  : PauseSafety::Check::Usual);
        if (!online) anrToken = request.value("anrToken").toString();
        std::function<bool(const QJsonObject&)> pin;
        if (request.value("recoverable").toBool()) pin = [signalReadFd = signalPipe[0]](const QJsonObject& identity) {
          const auto report = QJsonDocument(QJsonObject{{"pin", identity}}).toJson(QJsonDocument::Compact) + '\n';
          if (::write(STDOUT_FILENO, report.constData(), report.size()) != report.size()) return false;
          if (!ownerReady(signalReadFd, 1500)) return false;
          char ack[64]; const auto size = ::read(STDIN_FILENO, ack, sizeof(ack));
          return size == 7 && QByteArray(ack, size) == "pin-ok\n";
        };
        ok = !online && (anrToken.isEmpty() || GuideAnr::acquire(anrToken, environment));
        if (online) error = "The game is connected online.";
        else if (ok) ok = paused.stop(request.value("pid").toInteger(), request.value("start").toInteger(), &error, pin);
        else error = "Hyprland's unresponsive dialog could not be suppressed safely.";
        if (!ok) resume();
      } else if (request.value("action") == "resume") {
        resume();
      } else {
        ok = false;
      }
      const auto reply = QJsonDocument(QJsonObject{{"ok", ok}, {"online", online}, {"error", error}, {"stopped", paused.identities()}}).toJson(QJsonDocument::Compact) + '\n';
      if (::write(STDOUT_FILENO, reply.constData(), reply.size()) < 0) return 1;
    }
  }
  // EOF is the ownership boundary, including a crash or SIGKILL of Omakade.
  return 0;
}
