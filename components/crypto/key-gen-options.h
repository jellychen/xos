/**
 * @file key-gen-options.h
 * @brief Options for asymmetric key generation.
 */

#ifndef XOS_CRYPTO_KEY_GEN_OPTIONS_H
#define XOS_CRYPTO_KEY_GEN_OPTIONS_H

#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Crypto {

/**
 * @brief Family-specific parameters for an asymmetric key pair.
 */
struct KeyGenOptions {
    int           modulus_length_  = 2048;        // Modulus length in bits for RSA/DSA.
    std::uint32_t public_exponent_ = 65537;       // RSA public exponent.
    std::string   named_curve_;                   // EC group or named DH group.
    bool        explicit_ec_parameters_ = false;  // Encode EC parameters explicitly when supported.
    std::string hash_algorithm_;                  // Optional RSA-PSS digest restriction.
    std::string mgf1_hash_algorithm_;             // Optional RSA-PSS MGF1 digest restriction.
    std::optional<int> salt_length_;              // Optional RSA-PSS minimum salt size in bytes.
    int                divisor_length_ = 0;       // Optional DSA divisor size in bits.
};

}  // namespace XOS::Crypto

#endif
