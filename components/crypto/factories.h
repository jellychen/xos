/**
 * @file factories.h
 * @brief Native equivalents of the Node.js create* entry points.
 */

#ifndef XOS_CRYPTO_FACTORIES_H
#define XOS_CRYPTO_FACTORIES_H

#include "crypto-features.h"

#include "cipheriv.h"
#include "decipheriv.h"
#include "diffie-hellman-group.h"
#include "diffie-hellman.h"
#include "ecdh.h"
#include "encapsulation.h"
#include "hmac.h"
#include "sign.h"
#include "verify.h"

namespace XOS::Crypto {

#if XOS_CRYPTO_HAS_HASH
/**
 * @brief Creates an incremental digest.
 * @param algorithm Digest name.
 * @param outputLength Optional XOF length.
 * @return Active hash object.
 */
[[nodiscard]] inline Hash CreateHash(
    std::string_view           algorithm,
    std::optional<std::size_t> outputLength = {}) {
    return Hash(algorithm, outputLength);
}
#endif

#if XOS_CRYPTO_HAS_MAC
/**
 * @brief Creates an incremental HMAC with byte-oriented key material.
 * @param algorithm Digest name.
 * @param key Secret key bytes.
 * @return Active HMAC object.
 */
[[nodiscard]] inline Hmac CreateHmac(std::string_view algorithm, ByteView key) {
    return Hmac(algorithm, key);
}

/**
 * @brief Creates an incremental HMAC using a symmetric key object.
 * @param algorithm Digest name.
 * @param key Symmetric key object.
 * @return Active HMAC object.
 */
[[nodiscard]] Hmac CreateHmac(std::string_view algorithm, const KeyObject& key);

/**
 * @brief Creates a provider MAC.
 * @param algorithm MAC name.
 * @param key Secret key bytes.
 * @param digest Optional underlying digest name.
 * @param cipher Optional underlying cipher name.
 * @param iv Nonce for GMAC.
 * @param custom KMAC customization data.
 * @param outputLength Optional tag size in bytes.
 * @return Active MAC object.
 */
[[nodiscard]] inline Mac CreateMac(
    std::string_view           algorithm,
    ByteView                   key,
    std::string_view           digest       = {},
    std::string_view           cipher       = {},
    ByteView                   iv           = {},
    ByteView                   custom       = {},
    std::optional<std::size_t> outputLength = {}) {
    return Mac(algorithm, key, digest, cipher, iv, custom, outputLength);
}
#endif

#if XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Creates a cipher with an explicit key and IV.
 * @param algorithm Cipher name.
 * @param key Key bytes.
 * @param iv Initialization vector.
 * @param tagLength Requested authentication tag length.
 * @return Active cipher.
 */
[[nodiscard]] inline Cipheriv CreateCipheriv(
    std::string_view           algorithm,
    ByteView                   key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength = {}) {
    return Cipheriv(algorithm, key, iv, tagLength);
}

/**
 * @brief Creates a cipher using a secret key object.
 * @param algorithm Cipher name.
 * @param key Symmetric key object.
 * @param iv Initialization vector.
 * @param tagLength Requested authentication tag length.
 * @return Active cipher.
 */
[[nodiscard]] Cipheriv CreateCipheriv(
    std::string_view           algorithm,
    const KeyObject&           key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength = {});

/**
 * @brief Creates a decipher with an explicit key and IV.
 * @param algorithm Cipher name.
 * @param key Key bytes.
 * @param iv Initialization vector.
 * @param tagLength Requested authentication tag length.
 * @return Active decipher.
 */
[[nodiscard]] inline Decipheriv CreateDecipheriv(
    std::string_view           algorithm,
    ByteView                   key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength = {}) {
    return Decipheriv(algorithm, key, iv, tagLength);
}

/**
 * @brief Creates a decipher using a secret key object.
 * @param algorithm Cipher name.
 * @param key Symmetric key object.
 * @param iv Initialization vector.
 * @param tagLength Requested authentication tag length.
 * @return Active decipher.
 */
[[nodiscard]] Decipheriv CreateDecipheriv(
    std::string_view           algorithm,
    const KeyObject&           key,
    ByteView                   iv,
    std::optional<std::size_t> tagLength = {});
#endif

#if XOS_CRYPTO_HAS_SIGNATURE && XOS_CRYPTO_HAS_HASH
/**
 * @brief Creates an incremental signing object.
 * @param algorithm Digest name.
 * @return Active signing state.
 */
[[nodiscard]] inline Sign CreateSign(std::string_view algorithm) {
    return Sign(algorithm);
}

/**
 * @brief Creates an incremental verification object.
 * @param algorithm Digest name.
 * @return Active verification state.
 */
[[nodiscard]] inline Verify CreateVerify(std::string_view algorithm) {
    return Verify(algorithm);
}
#endif

#if XOS_CRYPTO_HAS_ECDH
/**
 * @brief Creates an elliptic-curve key agreement instance.
 * @param curve OpenSSL group name.
 * @return New EC key agreement instance.
 */
[[nodiscard]] inline ECDH CreateECDH(std::string_view curve) {
    return ECDH(curve);
}
#endif

#if XOS_CRYPTO_HAS_DIFFIE_HELLMAN
/**
 * @brief Creates finite-field key agreement with provided parameters.
 * @param prime Unsigned big-endian prime.
 * @param generator Unsigned big-endian generator or the default of two.
 * @return New finite-field key agreement instance.
 */
[[nodiscard]] inline DiffieHellman CreateDiffieHellman(ByteView prime, ByteView generator = {}) {
    return DiffieHellman(prime, generator);
}

/**
 * @brief Creates finite-field key agreement with generated parameters.
 * @param bits Exact bit length of the generated prime.
 * @param generator Integer generator.
 * @return New finite-field key agreement instance.
 */
[[nodiscard]] inline DiffieHellman CreateDiffieHellman(int bits, unsigned int generator = 2) {
    return DiffieHellman(bits, generator);
}

/**
 * @brief Creates key agreement using a standard MODP group.
 * @param group Standard MODP group name.
 * @return New agreement instance with fixed group parameters.
 */
[[nodiscard]] inline DiffieHellmanGroup CreateDiffieHellmanGroup(std::string_view group) {
    return DiffieHellmanGroup(group);
}

/**
 * @brief Looks up a MODP group and creates key agreement for it.
 * @param group Standard MODP group name.
 * @return New agreement instance with fixed group parameters.
 */
[[nodiscard]] inline DiffieHellmanGroup GetDiffieHellman(std::string_view group) {
    return CreateDiffieHellmanGroup(group);
}
#endif

}  // namespace XOS::Crypto

#endif
