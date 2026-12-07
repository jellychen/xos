/**
 * @file rsa-options.h
 * @brief Algorithm parameters for RSA encryption and recovery.
 */

#ifndef XOS_CRYPTO_RSA_OPTIONS_H
#define XOS_CRYPTO_RSA_OPTIONS_H

#include "bytes.h"

#include <optional>

namespace XOS::Crypto {

/**
 * @brief Optional padding, digest and label used by the RSA operations.
 */
struct RsaOptions {
    std::optional<int> padding_;             // Padding identifier from crypto constants.
    std::string_view   oaep_hash_ = "sha1";  // Digest used by OAEP and its MGF1 operation.
    ByteView           oaep_label_;          // Optional OAEP label.
};

}  // namespace XOS::Crypto

#endif
