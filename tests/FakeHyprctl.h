#pragma once

// A hyprctl on PATH for tests, and the client entries it answers with.

#include <QFile>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

namespace FakeHyprland {

// One `hyprctl -j clients` entry, on a line of its own so the fake can tag it.
inline QByteArray client(const QString& address, qint64 pid, const QString& tags = {},
                         int focus = 3, bool mapped = true) {
  return QStringLiteral("\n{\"address\":\"%1\",\"pid\":%2,\"mapped\":%3,\"tags\":[%4],"
                        "\"focusHistoryID\":%5}")
      .arg(address, QString::number(pid), mapped ? "true" : "false", tags, QString::number(focus))
      .toUtf8();
}

inline void write(const QString& path, const QByteArray& data) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write(data);
}

// A hyprctl on PATH that answers from files and records every call, one per line.
class FakeHyprctl {
public:
  FakeHyprctl() {
    const QString script = QStringLiteral(R"(#!/bin/sh
printf '%s|' "$@" >> '%1/calls'; printf '\n' >> '%1/calls'
case "$1 $2" in
  "eval return 1") cat '%1/available' ;;
  "-j clients") [ -e '%1/stalled' ] && exit 1; cat '%1/clients' ;;
  "-j activewindow") cat '%1/active' ;;
  eval*) cat '%1/eval'
    # A tag that worked shows on the window, as it does in Hyprland.
    case "$2" in *window.tag*)
      grep -q '^ok' '%1/eval' || exit 0
      a=$(printf '%s' "$2" | sed -n 's/.*address:\(0x[0-9a-fA-F]*\).*/\1/p')
      sed -i "/\"address\":\"$a\"/{s/\"tags\":\[\]/\"tags\":[\"game\"]/;t;s/\"tags\":\[/\"tags\":[\"game\",/}" '%1/clients' ;;
    esac ;;
esac
)")
                               .arg(dir.path());
    write(dir.filePath("hyprctl"), script.toUtf8());
    QFile::setPermissions(dir.filePath("hyprctl"),
                          QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    write(dir.filePath("available"), "ok\n");
    write(dir.filePath("eval"), "ok\n");
    write(dir.filePath("active"), "{}");
    write(dir.filePath("clients"), "[]");
    write(dir.filePath("calls"), {});
    oldPath = qgetenv("PATH");
    hadSignature = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    oldSignature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
    oldRuntime = qgetenv("XDG_RUNTIME_DIR");
    qputenv("PATH", (dir.path() + QLatin1Char(':')).toUtf8() + oldPath);
    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "fixture");
    // No event socket here, so only explicit scans read the windows.
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
  }
  ~FakeHyprctl() {
    qputenv("PATH", oldPath);
    qputenv("XDG_RUNTIME_DIR", oldRuntime);
    if (hadSignature)
      qputenv("HYPRLAND_INSTANCE_SIGNATURE", oldSignature);
    else
      qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
  }
  void set(const QString& name, const QByteArray& data) { write(dir.filePath(name), data); }
  QStringList calls() const {
    QFile file(dir.filePath("calls"));
    if (!file.open(QIODevice::ReadOnly))
      return {};
    return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  }
  int count(const QString& prefix) const {
    int n = 0;
    for (const auto& call : calls())
      n += call.startsWith(prefix) ? 1 : 0;
    return n;
  }

  QTemporaryDir dir;

private:
  QByteArray oldPath, oldSignature, oldRuntime;
  bool hadSignature = false;
};

// A real child process a fake window can belong to.

} // namespace FakeHyprland
