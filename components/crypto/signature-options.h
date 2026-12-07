/**
 * @file signature-options.h
 * @brief RSA padding and DSA signature encoding options.
 */

#ifndef XOS_CRYPTO_SIGNATURE_OPTIONS_H
#define XOS_CRYPTO_SIGNATURE_OPTIONS_H

#include <optional>

namespace XOS::Crypto {

/**
 * @brief Options shared by signing and verification.
 */
struct SignatureOptions {
    std::optional<int> padding_;      // Optional RSA padding constant.
    std::optional<int> salt_length_;  // Optional RSA-PSS salt length or special constant.
    bool ieee_p1363_ = false;         // Encode ECDSA and DSA signatures as fixed-width r || s.
};

}  // namespace XOS::Crypto

#endif
