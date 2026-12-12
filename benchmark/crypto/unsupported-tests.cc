/**
 * @file unsupported-tests.cc
 * @brief Validate the public SDK without a crypto provider, threads or exceptions.
 */

#include <crypto/crypto.h>

static_assert(!XOS_CRYPTO_HAS_BACKEND);
static_assert(!XOS_CRYPTO_HAS_HASH && !XOS_CRYPTO_HAS_MAC && !XOS_CRYPTO_HAS_CIPHER);
static_assert(!XOS_CRYPTO_HAS_PBKDF2 && !XOS_CRYPTO_HAS_HKDF && !XOS_CRYPTO_HAS_SCRYPT);
static_assert(!XOS_CRYPTO_HAS_ARGON2 && !XOS_CRYPTO_HAS_SIGNATURE && !XOS_CRYPTO_HAS_RSA_CIPHER);
static_assert(!XOS_CRYPTO_HAS_DIFFIE_HELLMAN && !XOS_CRYPTO_HAS_ECDH);
static_assert(!XOS_CRYPTO_HAS_KEY_AGREEMENT && !XOS_CRYPTO_HAS_KEM && !XOS_CRYPTO_HAS_PRIME);

/**
 * @brief Check that no algorithms are advertised by an unsupported build.
 * @return Zero on success, or the failed check number.
 */
int main() {
    using namespace XOS::Crypto;
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }
#if !XOS_CRYPTO_FREESTANDING
    if (!GetHashes().empty() || !GetCiphers().empty() || !GetMacs().empty() ||
        !GetCurves().empty()) {
        return 2;
    }
    if (GetCipherInfo("aes-128-gcm") || GetCipherInfo(1)) {
        return 3;
    }
#endif
    return 0;
}
