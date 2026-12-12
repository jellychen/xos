/**
 * @file jwk.h
 * @brief Conversion between provider keys and JSON Web Key members.
 */

#ifndef XOS_CRYPTO_JWK_H
#define XOS_CRYPTO_JWK_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "key-object.h"

#include <map>

namespace XOS::Crypto {

/**
 * @brief String-valued key material members for oct, RSA, EC and OKP keys.
 */
using Jwk = std::map<std::string, std::string, std::less<>>;

/**
 * @brief Imports JWK key material into an immutable key object.
 * @param jwk Key material members. A private key is selected when d is supplied.
 * @return Parsed key.
 */
[[nodiscard]] KeyObject ImportJwk(const Jwk& jwk);

/**
 * @brief Exports JWK key material members in canonical unpadded base64url.
 * @param key Secret, public or private key.
 * @return String-valued JWK material.
 */
[[nodiscard]] Jwk ExportJwk(const KeyObject& key);

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
