#include "app/SecretService.h"

#include <QHash>
#include <QMutexLocker>

#pragma push_macro("signals")
#undef signals
#include <libsecret/secret.h>
#pragma pop_macro("signals")

namespace {
const SecretSchema* schemaFor(const char* schemaName, const char* attribute) {
  static QHash<QByteArray, const SecretSchema*> schemas;
  const QByteArray key = QByteArray(schemaName) + '\0' + QByteArray(attribute);
  if (const auto it = schemas.constFind(key); it != schemas.constEnd()) {
    return *it;
  }
  const SecretSchema* schema = secret_schema_new(
      schemaName, SECRET_SCHEMA_NONE, attribute, SECRET_SCHEMA_ATTRIBUTE_STRING, nullptr);
  schemas.insert(key, schema);
  return schema;
}
} // namespace

namespace Keyring {

SecretResult lookup(const char* schemaName, const char* attribute, const char* value,
                    bool includeSecret) {
  QMutexLocker keyring(&secretServiceLock());
  GError* error = nullptr;
  gchar* password = secret_password_lookup_sync(schemaFor(schemaName, attribute), nullptr, &error,
                                                attribute, value, nullptr);
  SecretResult result;
  if (error != nullptr) {
    result.error = QString::fromUtf8(error->message);
    g_error_free(error);
  } else {
    result.success = true;
    if (password != nullptr) {
      result.found = true;
      if (includeSecret) {
        result.secret = QByteArray(password);
      }
      secret_password_free(password);
    }
  }
  return result;
}

SecretResult store(const char* schemaName, const char* label, const char* attribute,
                   const char* value, QByteArray secret) {
  QMutexLocker keyring(&secretServiceLock());
  GError* error = nullptr;
  SecretResult result;
  result.success = secret_password_store_sync(schemaFor(schemaName, attribute),
                                              SECRET_COLLECTION_DEFAULT, label, secret.constData(),
                                              nullptr, &error, attribute, value, nullptr);
  result.found = result.success;
  if (error != nullptr) {
    result.error = QString::fromUtf8(error->message);
    g_error_free(error);
  }
  secret.fill('\0');
  return result;
}

SecretResult clear(const char* schemaName, const char* attribute, const char* value) {
  QMutexLocker keyring(&secretServiceLock());
  GError* error = nullptr;
  secret_password_clear_sync(schemaFor(schemaName, attribute), nullptr, &error, attribute, value,
                             nullptr);
  SecretResult result;
  if (error != nullptr) {
    result.error = QString::fromUtf8(error->message);
    g_error_free(error);
  } else {
    result.success = true;
  }
  return result;
}

} // namespace Keyring
