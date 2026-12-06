#include "sources/romm/RommCredentials.h"

#include "app/SecretService.h"
#include "sources/romm/RommCatalog.h"

namespace {
constexpr auto kSecretSchema = "io.github.tsouth89.Omakade.RomM";
} // namespace

RommCredentialResult RommCredentials::load(const QUrl& server) {
  const auto normalized = RommCatalog::serverUrl(server);
  if (normalized.isEmpty())
    return {false, {}, "Invalid RomM server."};
  const QByteArray serverKey = normalized.toEncoded();
  const SecretResult lookup = Keyring::lookup(kSecretSchema, "server", serverKey.constData(), true);
  if (!lookup.success)
    return {false, {}, "Could not read the RomM token from the system keyring."};
  if (!lookup.secret.isEmpty() && !RommCatalog::validToken(lookup.secret))
    return {false, {}, "The saved RomM Client API Token is invalid."};
  return {true, lookup.secret, {}};
}

RommCredentialResult RommCredentials::store(const QUrl& server, const QByteArray& token) {
  const auto normalized = RommCatalog::serverUrl(server);
  if (normalized.isEmpty() || (!token.isEmpty() && !RommCatalog::validToken(token)))
    return {false, {}, "Check the RomM server and Client API Token."};
  const QByteArray serverKey = normalized.toEncoded();
  const SecretResult result = token.isEmpty()
      ? Keyring::clear(kSecretSchema, "server", serverKey.constData())
      : Keyring::store(kSecretSchema, "Omakade RomM Client API Token", "server",
                             serverKey.constData(), token);
  return {result.success, {},
          result.success ? QString{} : "Could not update the RomM token in the system keyring."};
}
