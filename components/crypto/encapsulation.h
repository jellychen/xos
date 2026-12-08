/**
 * @file encapsulation.h
 * @brief Key encapsulation and decapsulation.
 */

#ifndef XOS_CRYPTO_ENCAPSULATION_H
#define XOS_CRYPTO_ENCAPSULATION_H

#include "crypto-features.h"

#include "key-object.h"

namespace XOS::Crypto {

#if XOS_CRYPTO_HAS_KEM
/**
 * @brief Result of encapsulating a fresh shared key.
 */
struct Encapsulation {
    Bytes shared_key_;  // Secret shared with the holder of the private key.
    Bytes ciphertext_;  // Encapsulation to transmit to the private-key holder.
};

/**
 * @brief Encapsulates a fresh shared secret for a public key.
 * @param key KEM-compatible key (ML-KEM, RSA, supported EC or XDH).
 * @return Encapsulation and secret.
 */
[[nodiscard]] Encapsulation Encapsulate(const KeyObject& key);

/**
 * @brief Recovers the shared secret using a private key.
 * @param key KEM-compatible private key.
 * @param ciphertext Encapsulation bytes.
 * @return Shared secret.
 */
[[nodiscard]] Bytes Decapsulate(const KeyObject& key, ByteView ciphertext);
#endif

#if XOS_CRYPTO_HAS_KEY_AGREEMENT
/**
 * @brief Derives a shared secret using DH, ECDH, X25519 or X448 key objects.
 * @param privateKey Local private key.
 * @param publicKey Peer's public key.
 * @return Derived shared secret.
 */
[[nodiscard]] Bytes DeriveSharedSecret(const KeyObject& privateKey, const KeyObject& publicKey);
#endif

}  // namespace XOS::Crypto

#endif
