/**
 * @file key-pair.h
 * @brief Asymmetric key pair generation.
 */

#ifndef XOS_CRYPTO_KEY_PAIR_H
#define XOS_CRYPTO_KEY_PAIR_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "key-gen-options.h"
#include "key-object.h"

namespace XOS::Crypto {

/**
 * @brief An independent public handle and the associated private key.
 */
struct KeyPair {
    KeyObject public_key_;
    KeyObject private_key_;
};

/**
 * @brief Generates an asymmetric key pair.
 * @param type Node-style algorithm name, for example rsa, ec, ed25519 or ml-kem-768.
 * @param options Algorithm-specific generation parameters.
 * @return Independent public and private key objects.
 */
[[nodiscard]] KeyPair GenerateKeyPairSync(std::string_view type, const KeyGenOptions& options = {});

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
