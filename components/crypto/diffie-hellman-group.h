/**
 * @file diffie-hellman-group.h
 * @brief Finite-field key agreement using standard MODP parameters.
 */

#ifndef XOS_CRYPTO_DIFFIE_HELLMAN_GROUP_H
#define XOS_CRYPTO_DIFFIE_HELLMAN_GROUP_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_DIFFIE_HELLMAN
#include "diffie-hellman.h"

namespace XOS::Crypto {

/**
 * @brief Named MODP agreement with key generation and no independent key setters.
 */
class DiffieHellmanGroup final : private DiffieHellman {
public:

    /**
     * @brief Loads a standard MODP group by name.
     * @param group Node-style group name.
     */
    explicit DiffieHellmanGroup(std::string_view group) : DiffieHellman(group) {
    }

    using DiffieHellman::ComputeSecret;
    using DiffieHellman::GenerateKeys;
    using DiffieHellman::GetGenerator;
    using DiffieHellman::GetPrime;
    using DiffieHellman::GetPrivateKey;
    using DiffieHellman::GetPublicKey;
    using DiffieHellman::VerifyError;
};

}  // namespace XOS::Crypto
#endif

#endif
