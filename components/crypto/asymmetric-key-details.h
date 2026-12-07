/**
 * @file asymmetric-key-details.h
 * @brief Metadata returned by asymmetric key inspection.
 */

#ifndef XOS_CRYPTO_ASYMMETRIC_KEY_DETAILS_H
#define XOS_CRYPTO_ASYMMETRIC_KEY_DETAILS_H

#include "bytes.h"

#include <optional>
#include <string>

namespace XOS::Crypto {

/**
 * @brief Key family properties. Fields stay empty for algorithms that do not define them.
 */
struct AsymmetricKeyDetails {
    std::optional<int>         modulus_length_;   // RSA or DSA modulus size, in bits.
    Bytes                      public_exponent_;  // RSA exponent as a big-endian magnitude.
    std::optional<int>         divisor_length_;   // DSA divisor size, in bits.
    std::optional<std::string> named_curve_;      // Named EC group.
    std::optional<std::string> hash_;             // Restricted RSA-PSS digest.
    std::optional<std::string> mgf1_hash_;        // Restricted RSA-PSS MGF1 digest.
    std::optional<int>         salt_length_;      // Restricted RSA-PSS minimum salt length.
};

}  // namespace XOS::Crypto

#endif
