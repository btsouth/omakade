#pragma once

#include <QByteArray>
#include <QRecursiveMutex>
#include <QString>

struct SecretResult {
  bool success = false;
  bool found = false;
  QByteArray secret;
  QString error;
};

// One lock for every keyring call in the process.
//
// Services read credentials on worker threads as the app starts, and libsecret registers its
// GObject types the first time a schema is built. Two threads doing that at once race, and
// registration fails with "cannot register existing type", making subsequent lookups fail
// silently. Recursive because a worker may hold it across a multi-step lookup/clear.
inline QRecursiveMutex& secretServiceLock() {
  static QRecursiveMutex lock;
  return lock;
}

namespace Keyring {
[[nodiscard]] SecretResult lookup(const char* schemaName, const char* attribute, const char* value,
                                  bool includeSecret);
[[nodiscard]] SecretResult store(const char* schemaName, const char* label, const char* attribute,
                                 const char* value, QByteArray secret);
[[nodiscard]] SecretResult clear(const char* schemaName, const char* attribute, const char* value);
} // namespace Keyring
