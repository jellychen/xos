/**
 * @file argon2-parameters.h
 * @brief Parameters for Argon2 password hashing.
 */

#ifndef XOS_CRYPTO_ARGON2_PARAMETERS_H
#define XOS_CRYPTO_ARGON2_PARAMETERS_H

#include "bytes.h"

namespace XOS::Crypto {

/**
 * @brief Argon2 v1.3 parameters and borrowed inputs for one synchronous operation.
 */
struct Argon2Parameters {
    ByteView      message_;              // Password or input key material.
    ByteView      nonce_;                // Salt, at least eight bytes.
    std::uint32_t parallelism_ = 1;      // Number of lanes.
    std::uint32_t tag_length_  = 32;     // Output size in bytes.
    std::uint32_t memory_      = 65536;  // Memory in KiB.
    std::uint32_t passes_      = 3;      // Number of iterations.
    ByteView      secret_;               // Optional keyed input.
    ByteView      associated_data_;      // Optional associated data.
};

}  // namespace XOS::Crypto

#endif
